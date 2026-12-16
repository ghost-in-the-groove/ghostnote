// SPDX-License-Identifier: AGPL-3.0-or-later
#include "rig_browser_list.hpp"

#include <ghostnote/core/builtin_rigs.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/files/file_name.hpp>
#include <ghostnote/io/native_format.hpp>

#include <QCoreApplication>
#include <QDir>

#include <algorithm>
#include <utility>

namespace ghostnote::app {

namespace {

// The shares of a core that part the classes of cost (ADR-0441, section 4).
constexpr double kLightBelow = 0.02;
constexpr double kMediumUpTo = 0.05;

QString qstring(std::string_view text) {
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

const audio::MemoryCostStore& noTimings() {
    static const audio::MemoryCostStore none;
    return none;
}

RigCostReading readingOf(const core::Rig& rig, const audio::CostStore& store, double rate) {
    const audio::RigCost cost = audio::predictedCost(rig, rate, store);
    return RigCostReading{.share = cost.share, .timed = cost.unmeasured == 0, .pending = false};
}

QString fileKey(const QString& file, std::uint64_t size) {
    return file + QLatin1Char('|') + QString::number(size);
}

QString styleTitle(const QString& style) {
    if (style == QLatin1String("clean")) {
        return QCoreApplication::translate("ghostnote::app::RigBrowserList", "Clean");
    }
    if (style == QLatin1String("crunch")) {
        return QCoreApplication::translate("ghostnote::app::RigBrowserList", "Crunch");
    }
    if (style == QLatin1String("lead")) {
        return QCoreApplication::translate("ghostnote::app::RigBrowserList", "Lead");
    }
    if (style == QLatin1String("metal")) {
        return QCoreApplication::translate("ghostnote::app::RigBrowserList", "Metal");
    }
    if (style == QLatin1String("bass")) {
        return QCoreApplication::translate("ghostnote::app::RigBrowserList", "Bass");
    }
    if (style == QLatin1String("acoustic")) {
        return QCoreApplication::translate("ghostnote::app::RigBrowserList", "Acoustic");
    }
    return style;
}

QString gainTitle(const QString& gain) {
    if (gain == QLatin1String("low")) {
        return QCoreApplication::translate("ghostnote::app::RigBrowserList", "Low gain");
    }
    if (gain == QLatin1String("medium")) {
        return QCoreApplication::translate("ghostnote::app::RigBrowserList", "Medium gain");
    }
    if (gain == QLatin1String("high")) {
        return QCoreApplication::translate("ghostnote::app::RigBrowserList", "High gain");
    }
    return gain;
}

QString costWord(const QString& costClass) {
    if (costClass == QLatin1String("light")) {
        return QCoreApplication::translate("ghostnote::app::RigBrowserList", "Light");
    }
    if (costClass == QLatin1String("medium")) {
        return QCoreApplication::translate("ghostnote::app::RigBrowserList", "Medium");
    }
    if (costClass == QLatin1String("heavy")) {
        return QCoreApplication::translate("ghostnote::app::RigBrowserList", "Heavy");
    }
    if (costClass == QLatin1String("untimed")) {
        return QCoreApplication::translate("ghostnote::app::RigBrowserList", "Cost not timed yet");
    }
    if (costClass == QLatin1String("pending")) {
        return QCoreApplication::translate("ghostnote::app::RigBrowserList",
                                           "Working out the cost");
    }
    return {};
}

QString costText(const RigCostReading& reading) {
    const QString klass = costClassOf(reading);
    if (klass == QLatin1String("light") || klass == QLatin1String("medium") ||
        klass == QLatin1String("heavy")) {
        return QCoreApplication::translate("ghostnote::app::RigBrowserList", "%1, %2 % of a core")
            .arg(costWord(klass), reading.share < 0.001
                                      ? QStringLiteral("<0.1")
                                      : QString::number(reading.share * 100.0, 'f', 1));
    }
    return costWord(klass);
}

QVariantMap chip(const QString& value, const QString& title) {
    return QVariantMap{{QStringLiteral("value"), value}, {QStringLiteral("title"), title}};
}

} // namespace

QString costClassOf(const RigCostReading& reading) {
    if (reading.pending) {
        return QStringLiteral("pending");
    }
    if (!reading.timed) {
        return QStringLiteral("untimed");
    }
    if (reading.share < kLightBelow) {
        return QStringLiteral("light");
    }
    return reading.share <= kMediumUpTo ? QStringLiteral("medium") : QStringLiteral("heavy");
}

RigBrowserList::RigBrowserList(QObject* parent) : QAbstractListModel(parent), lane_(this) {
    rebuild();
}

RigBrowserList::~RigBrowserList() = default;

int RigBrowserList::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : count();
}

QVariant RigBrowserList::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= count()) {
        return {};
    }
    const Entry& entry = all_[shown_[static_cast<std::size_t>(index.row())]];
    switch (role) {
    case Qt::DisplayRole:
    case NameRole:
        return entry.label;
    case KeyRole:
        return entry.key;
    case BuiltinRole:
        return entry.builtin;
    case FileRole:
        return entry.file;
    case StyleRole:
        return entry.style;
    case GainRole:
        return entry.gain;
    case TagsRole: {
        QStringList parts;
        if (!entry.style.isEmpty()) {
            parts << styleTitle(entry.style).toLower();
        }
        if (!entry.gain.isEmpty()) {
            parts << gainTitle(entry.gain).toLower();
        }
        return parts.join(QStringLiteral(", "));
    }
    case DescriptionRole:
        return entry.description;
    case FavouriteRole:
        return entry.favourite;
    case RecentRole:
        return static_cast<qulonglong>(entry.recent);
    case ProblemRole:
        return entry.problem;
    case CostClassRole:
        return entry.problem.isEmpty() ? costClassOf(entry.cost) : QString();
    case CostShareRole:
        return entry.cost.timed && !entry.cost.pending ? entry.cost.share : -1.0;
    case CostTextRole:
        return entry.problem.isEmpty() ? costText(entry.cost) : QString();
    case SpeechRole:
        return speech(entry);
    default:
        return {};
    }
}

QHash<int, QByteArray> RigBrowserList::roleNames() const {
    return {{NameRole, "name"},           {KeyRole, "key"},
            {BuiltinRole, "builtin"},     {FileRole, "file"},
            {StyleRole, "style"},         {GainRole, "gain"},
            {TagsRole, "tags"},           {DescriptionRole, "description"},
            {FavouriteRole, "favourite"}, {RecentRole, "recent"},
            {ProblemRole, "problem"},     {CostClassRole, "costClass"},
            {CostShareRole, "costShare"}, {CostTextRole, "costText"},
            {SpeechRole, "speech"}};
}

QString RigBrowserList::speech(const Entry& entry) const {
    // "Crunch, crunch, medium gain, light": the name, the tags, the cost.
    QStringList parts{entry.label};
    if (!entry.style.isEmpty()) {
        parts << styleTitle(entry.style).toLower();
    }
    if (!entry.gain.isEmpty()) {
        parts << gainTitle(entry.gain).toLower();
    }
    if (!entry.problem.isEmpty()) {
        parts << tr("cannot be read: %1").arg(entry.problem);
    } else {
        parts << costWord(costClassOf(entry.cost)).toLower();
    }
    if (entry.favourite) {
        parts << tr("favourite");
    }
    return parts.join(QStringLiteral(", "));
}

void RigBrowserList::setLibrary(RigLibraryModel* library) {
    if (library_ == library) {
        return;
    }
    if (library_) {
        disconnect(library_, nullptr, this, nullptr);
    }
    library_ = library;
    if (library_) {
        connect(library_, &RigLibraryModel::countChanged, this, &RigBrowserList::rebuild);
    }
    rebuild();
}

void RigBrowserList::setCosts(std::shared_ptr<const audio::CostStore> store, double rate) {
    store_ = std::move(store);
    rate_ = rate;
    fileCosts_.clear();
    rebuild();
}

void RigBrowserList::setSearchText(const QString& text) {
    if (text != searchText_) {
        searchText_ = text;
        refilter();
        emit filterChanged();
    }
}

void RigBrowserList::setStyle(const QString& style) {
    if (style != style_) {
        style_ = style;
        refilter();
        emit filterChanged();
    }
}

void RigBrowserList::setGain(const QString& gain) {
    if (gain != gain_) {
        gain_ = gain;
        refilter();
        emit filterChanged();
    }
}

void RigBrowserList::setCost(const QString& cost) {
    if (cost != cost_) {
        cost_ = cost;
        refilter();
        emit filterChanged();
    }
}

void RigBrowserList::setFavouritesOnly(bool on) {
    if (on != favouritesOnly_) {
        favouritesOnly_ = on;
        refilter();
        emit filterChanged();
    }
}

void RigBrowserList::setRecentOnly(bool on) {
    if (on != recentOnly_) {
        recentOnly_ = on;
        refilter();
        emit filterChanged();
    }
}

QVariantList RigBrowserList::styles() {
    QVariantList list;
    for (const char* name : {"clean", "crunch", "lead", "metal", "bass", "acoustic"}) {
        const QString value = QString::fromLatin1(name);
        list.push_back(chip(value, styleTitle(value)));
    }
    return list;
}

QVariantList RigBrowserList::gains() {
    QVariantList list;
    for (const char* name : {"low", "medium", "high"}) {
        const QString value = QString::fromLatin1(name);
        list.push_back(chip(value, gainTitle(value)));
    }
    return list;
}

QVariantList RigBrowserList::costs() {
    QVariantList list;
    for (const char* name : {"light", "medium", "heavy"}) {
        const QString value = QString::fromLatin1(name);
        list.push_back(chip(value, costWord(value)));
    }
    return list;
}

void RigBrowserList::rebuild() {
    std::vector<Entry> all;
    const auto programs = core::builtinRigs();
    all.reserve(programs.size() + (library_ ? static_cast<std::size_t>(library_->rowCount()) : 0));
    for (std::size_t place = 0; place < programs.size(); ++place) {
        const core::BuiltinRig& each = programs[place];
        Entry entry;
        entry.builtin = true;
        entry.builtinPlace = place;
        entry.key = QStringLiteral("builtin:") + qstring(each.name);
        entry.label = qstring(each.title);
        entry.description = qstring(each.description);
        entry.style = qstring(core::nameOf(each.style));
        entry.gain = qstring(core::nameOf(each.gain));
        all.push_back(std::move(entry));
    }
    if (library_) {
        for (int row = 0; row < library_->rowCount(); ++row) {
            const QModelIndex at = library_->index(row);
            Entry entry;
            entry.file = library_->data(at, RigLibraryModel::FileRole).toString();
            entry.key = QStringLiteral("file:") + entry.file;
            entry.label = library_->data(at, RigLibraryModel::NameRole).toString();
            entry.style = library_->data(at, RigLibraryModel::StyleRole).toString();
            entry.gain = library_->data(at, RigLibraryModel::GainRole).toString();
            entry.favourite = library_->data(at, RigLibraryModel::FavouriteRole).toBool();
            entry.recent = library_->data(at, RigLibraryModel::RecentRole).toULongLong();
            entry.size = library_->data(at, RigLibraryModel::SizeRole).toULongLong();
            const QString error = library_->data(at, RigLibraryModel::ErrorRole).toString();
            if (!error.isEmpty()) {
                entry.problem = tr("not a rig this version reads");
            }
            if (const auto known = fileCosts_.constFind(fileKey(entry.file, entry.size));
                known != fileCosts_.constEnd()) {
                entry.cost = *known;
            }
            all.push_back(std::move(entry));
        }
    }
    all_ = std::move(all);
    costBuiltins();
    costFiles();
    refilter();
}

void RigBrowserList::costBuiltins() {
    const audio::CostStore& store = store_ ? *store_ : noTimings();
    for (Entry& entry : all_) {
        if (entry.builtin) {
            entry.cost = readingOf(core::builtinRigs()[entry.builtinPlace].rig, store, rate_);
        }
    }
}

void RigBrowserList::costFiles() {
    std::vector<std::pair<QString, QString>> wanted; // key, file
    for (const Entry& entry : all_) {
        if (!entry.builtin && entry.problem.isEmpty() && entry.cost.pending) {
            wanted.emplace_back(fileKey(entry.file, entry.size), entry.file);
        }
    }
    if (wanted.empty() || !library_) {
        return;
    }
    const QString folder = library_->folder();
    auto store = store_;
    const double rate = rate_;
    lane_.request(
        [wanted = std::move(wanted), folder, store = std::move(store), rate] {
            Costed out;
            const audio::CostStore& timings = store ? *store : noTimings();
            for (const auto& [key, file] : wanted) {
                const QString path = QDir(folder).filePath(file);
                auto opened = io::openRigFile(files::pathFromUtf8(path.toUtf8().toStdString()));
                ++out.opened;
                if (!opened) {
                    out.rigs.emplace_back(
                        key, RigCostReading{.share = 0.0, .timed = false, .pending = false});
                    continue;
                }
                out.rigs.emplace_back(key, readingOf(opened->rig, timings, rate));
            }
            return out;
        },
        [this](const Costed& done) {
            filesCosted_ += done.opened;
            for (const auto& [key, reading] : done.rigs) {
                fileCosts_.insert(key, reading);
            }
            for (Entry& entry : all_) {
                if (const auto known = fileCosts_.constFind(fileKey(entry.file, entry.size));
                    !entry.builtin && known != fileCosts_.constEnd()) {
                    entry.cost = *known;
                }
            }
            refilter();
            emit costsChanged();
        });
}

bool RigBrowserList::passes(const Entry& entry, const QStringList& words) const {
    if (recentOnly_ && (entry.builtin || entry.recent == 0)) {
        return false;
    }
    if (favouritesOnly_ && !entry.favourite) {
        return false;
    }
    if (!style_.isEmpty() && entry.style != style_) {
        return false;
    }
    if (!gain_.isEmpty() && entry.gain != gain_) {
        return false;
    }
    if (!cost_.isEmpty() && (!entry.problem.isEmpty() || costClassOf(entry.cost) != cost_)) {
        return false;
    }
    for (const QString& word : words) {
        if (!entry.label.contains(word, Qt::CaseInsensitive) &&
            !entry.file.contains(word, Qt::CaseInsensitive)) {
            return false;
        }
    }
    return true;
}

void RigBrowserList::refilter() {
    const QStringList words = searchText_.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    std::vector<std::size_t> shown;
    for (std::size_t place = 0; place < all_.size(); ++place) {
        if (passes(all_[place], words)) {
            shown.push_back(place);
        }
    }
    if (recentOnly_) {
        std::ranges::stable_sort(shown, [this](std::size_t a, std::size_t b) {
            return all_[a].recent > all_[b].recent;
        });
    }
    if (shown != shown_) {
        beginResetModel();
        shown_ = std::move(shown);
        endResetModel();
    } else if (!shown_.empty()) {
        emit dataChanged(createIndex(0, 0), createIndex(count() - 1, 0));
    }
    emit countChanged();
}

QString RigBrowserList::keyAt(int row) const {
    return row >= 0 && row < count() ? all_[shown_[static_cast<std::size_t>(row)]].key : QString();
}

int RigBrowserList::rowOf(const QString& key) const {
    for (std::size_t row = 0; row < shown_.size(); ++row) {
        if (all_[shown_[row]].key == key) {
            return static_cast<int>(row);
        }
    }
    return -1;
}

bool RigBrowserList::builtinAt(int row) const {
    return row >= 0 && row < count() && all_[shown_[static_cast<std::size_t>(row)]].builtin;
}

QString RigBrowserList::fileAt(int row) const {
    return row >= 0 && row < count() ? all_[shown_[static_cast<std::size_t>(row)]].file : QString();
}

bool RigBrowserList::usableAt(int row) const {
    return row >= 0 && row < count() &&
           all_[shown_[static_cast<std::size_t>(row)]].problem.isEmpty();
}

RigCostReading RigBrowserList::costAt(int row) const {
    return row >= 0 && row < count() ? all_[shown_[static_cast<std::size_t>(row)]].cost
                                     : RigCostReading{};
}

std::optional<core::Rig> RigBrowserList::rigAt(int row, QStringList* warnings) {
    if (!usableAt(row)) {
        return std::nullopt;
    }
    const Entry& entry = all_[shown_[static_cast<std::size_t>(row)]];
    if (warnings != nullptr) {
        warnings->clear();
    }
    if (entry.builtin) {
        return core::builtinRigs()[entry.builtinPlace].rig;
    }
    return library_ ? library_->openRig(entry.file, warnings) : std::nullopt;
}

} // namespace ghostnote::app
