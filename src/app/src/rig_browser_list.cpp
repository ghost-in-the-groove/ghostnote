// SPDX-License-Identifier: AGPL-3.0-or-later
#include "rig_browser_list.hpp"

#include <ghostnote/core/builtin_rigs.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/files/file_name.hpp>
#include <ghostnote/io/native_format.hpp>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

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

// The keys of the blocks of `rig` that cost enough to be timed.
std::vector<std::string> keysOf(const core::Rig& rig, double rate) {
    std::vector<std::string> keys;
    for (audio::BlockCost& block : audio::predictedCost(rig, rate, noTimings()).blocks) {
        if (!block.key.empty()) {
            keys.push_back(std::move(block.key));
        }
    }
    return keys;
}

RigCostReading readingOfKeys(const std::vector<std::string>& keys, const audio::CostStore& store) {
    RigCostReading reading{.share = 0.0, .timed = true, .pending = false};
    for (const std::string& key : keys) {
        if (const std::optional<double> share = store.get(key)) {
            reading.share += *share;
        } else {
            reading.timed = false;
        }
    }
    return reading;
}

QString fileKey(const QString& file, std::uint64_t size, std::int64_t modified) {
    return file + QLatin1Char('|') + QString::number(size) + QLatin1Char('|') +
           QString::number(modified);
}

// What the folder keeps of the keys of its files' rigs: for each file its size
// and date as the index holds them, so that a file that changed is read again.
constexpr int kKeysVersion = 1;

QString keysPath(const QString& folder) {
    return QDir(folder).filePath(QStringLiteral("cost_keys.json"));
}

QHash<QString, RigFileKeys> readKeys(const QString& folder, double rate) {
    QHash<QString, RigFileKeys> kept;
    QFile file(keysPath(folder));
    constexpr qint64 kLargest = 8LL << 20;
    if (!file.exists() || file.size() > kLargest || !file.open(QIODevice::ReadOnly)) {
        return kept;
    }
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll());
    const QJsonObject root = document.object();
    if (root.value(QLatin1String("version")).toInt() != kKeysVersion ||
        root.value(QLatin1String("rate")).toDouble() != rate) {
        return kept;
    }
    for (const QJsonValue& value : root.value(QLatin1String("rigs")).toArray()) {
        const QJsonObject one = value.toObject();
        std::vector<std::string> keys;
        for (const QJsonValue& key : one.value(QLatin1String("keys")).toArray()) {
            keys.push_back(key.toString().toStdString());
        }
        kept.insert(fileKey(one.value(QLatin1String("file")).toString(),
                            one.value(QLatin1String("size")).toString().toULongLong(),
                            one.value(QLatin1String("modified")).toString().toLongLong()),
                    RigFileKeys{.keys = std::move(keys),
                                .readable = one.value(QLatin1String("readable")).toBool(true)});
    }
    return kept;
}

// One file's row in the kept keys.
struct KeptFile {
    QString file;
    std::uint64_t size = 0;
    std::int64_t modified = 0;
    RigFileKeys keys;
};

void writeKeys(const QString& folder, double rate, const std::vector<KeptFile>& files) {
    QJsonArray rigs;
    for (const KeptFile& each : files) {
        QJsonArray keys;
        for (const std::string& key : each.keys.keys) {
            keys.append(qstring(key));
        }
        rigs.append(QJsonObject{{QLatin1String("file"), each.file},
                                {QLatin1String("size"), QString::number(each.size)},
                                {QLatin1String("modified"), QString::number(each.modified)},
                                {QLatin1String("readable"), each.keys.readable},
                                {QLatin1String("keys"), keys}});
    }
    QSaveFile out(keysPath(folder));
    if (!out.open(QIODevice::WriteOnly)) {
        return; // a folder that cannot be written costs its files again next time
    }
    out.write(QJsonDocument(QJsonObject{{QLatin1String("version"), kKeysVersion},
                                        {QLatin1String("rate"), rate},
                                        {QLatin1String("rigs"), rigs}})
                  .toJson(QJsonDocument::Compact));
    out.commit();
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
    if (rate != rate_) {
        // Keys carry the rate: the files' rigs are looked at again.
        fileKeys_.clear();
        keysRead_ = false;
        inFlight_.clear();
    }
    rate_ = rate;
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
            entry.modified = library_->data(at, RigLibraryModel::ModifiedRole).toLongLong();
            const QString error = library_->data(at, RigLibraryModel::ErrorRole).toString();
            if (!error.isEmpty()) {
                entry.problem = tr("not a rig this version reads");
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

void RigBrowserList::readKeptKeys() {
    if (!library_) {
        return;
    }
    const QString folder = library_->folder();
    if (keysRead_ && folder == keysFolder_) {
        return;
    }
    if (folder != keysFolder_) {
        fileKeys_.clear(); // another folder's files
    }
    keysRead_ = true;
    keysFolder_ = folder;
    const QHash<QString, RigFileKeys> kept = readKeys(folder, rate_);
    for (auto at = kept.constBegin(); at != kept.constEnd(); ++at) {
        if (!fileKeys_.contains(at.key())) {
            fileKeys_.insert(at.key(), at.value());
        }
    }
}

void RigBrowserList::applyFileCosts() {
    const audio::CostStore& store = store_ ? *store_ : noTimings();
    for (Entry& entry : all_) {
        if (entry.builtin || !entry.problem.isEmpty()) {
            continue;
        }
        const auto known = fileKeys_.constFind(fileKey(entry.file, entry.size, entry.modified));
        if (known == fileKeys_.constEnd()) {
            entry.cost = RigCostReading{};
        } else if (!known->readable) {
            entry.cost = RigCostReading{.share = 0.0, .timed = false, .pending = false};
        } else {
            entry.cost = readingOfKeys(known->keys, store);
        }
    }
}

void RigBrowserList::costFiles() {
    readKeptKeys();
    applyFileCosts();
    struct Wanted {
        QString file;
        std::uint64_t size = 0;
        std::int64_t modified = 0;
    };
    std::vector<Wanted> wanted;
    std::vector<KeptFile> known;
    for (const Entry& entry : all_) {
        if (entry.builtin || !entry.problem.isEmpty()) {
            continue;
        }
        const auto kept = fileKeys_.constFind(fileKey(entry.file, entry.size, entry.modified));
        if (kept == fileKeys_.constEnd()) {
            wanted.push_back({entry.file, entry.size, entry.modified});
        } else {
            known.push_back({entry.file, entry.size, entry.modified, *kept});
        }
    }
    if (wanted.empty() || !library_) {
        return;
    }
    QStringList asked;
    asked.reserve(static_cast<qsizetype>(wanted.size()));
    for (const Wanted& each : wanted) {
        asked.push_back(fileKey(each.file, each.size, each.modified));
    }
    if (lane_.busy() && asked == inFlight_ && keysFolder_ == inFlightFolder_) {
        return;
    }
    inFlight_ = asked;
    inFlightFolder_ = keysFolder_;
    const QString folder = library_->folder();
    const double rate = rate_;
    lane_.request(
        [wanted = std::move(wanted), known = std::move(known), folder, rate] {
            Costed out;
            std::vector<KeptFile> all = known;
            for (const Wanted& each : wanted) {
                const QString path = QDir(folder).filePath(each.file);
                auto opened = io::openRigFile(files::pathFromUtf8(path.toUtf8().toStdString()));
                ++out.opened;
                RigFileKeys keys;
                if (opened) {
                    keys.keys = keysOf(opened->rig, rate);
                } else {
                    keys.readable = false;
                }
                all.push_back({each.file, each.size, each.modified, keys});
                out.rigs.emplace_back(fileKey(each.file, each.size, each.modified),
                                      std::move(keys));
            }
            writeKeys(folder, rate, all);
            return out;
        },
        [this, rate](const Costed& done) {
            if (rate != rate_) {
                return; // the rate moved on: the keys were made for another
            }
            inFlight_.clear();
            filesCosted_ += done.opened;
            for (const auto& [key, keys] : done.rigs) {
                fileKeys_.insert(key, keys);
            }
            applyFileCosts();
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
