// SPDX-License-Identifier: AGPL-3.0-or-later
#include "effect_chain_editor.hpp"

#include <ghostnote/core/effect_defaults.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/parameter_text.hpp>
#include <ghostnote/core/song.hpp>

#include "effect_view.hpp"
#include "mix_lane.hpp"
#include <QStringList>
#include <QVariantMap>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <exception>
#include <limits>
#include <span>
#include <vector>
#include <stdexcept>
#include <string>
#include <utility>

namespace ghostnote::app {

namespace {

// The kinds as the Add menu lists them: what a song built around guitars
// needs most first (docs/effects-study.md, section 10), the utility last.
constexpr std::array kMenuOrder{
    core::EffectKind::Equalizer,       core::EffectKind::Compressor, core::EffectKind::Saturation,
    core::EffectKind::Reverb,          core::EffectKind::Delay,      core::EffectKind::Limiter,
    core::EffectKind::TransientShaper, core::EffectKind::Multiband,  core::EffectKind::Overdrive,
    core::EffectKind::Distortion,      core::EffectKind::Fuzz,       core::EffectKind::Utility,
};
static_assert(kMenuOrder.size() == core::kEnumCount<core::EffectKind>,
              "every kind of effect is offered");

std::optional<core::Bus> busNamed(const QString& chain) {
    if (chain == QLatin1String("reverb")) {
        return core::Bus::Reverb;
    }
    if (chain == QLatin1String("delay")) {
        return core::Bus::Delay;
    }
    if (chain == QLatin1String("master")) {
        return core::Bus::Master;
    }
    return std::nullopt;
}

} // namespace

EffectChainEditor::EffectChainEditor(QObject* parent) : QAbstractListModel(parent) {}

void EffectChainEditor::setDocument(ScoreDocument* document) {
    if (document_ == document) {
        return;
    }
    if (document_) {
        disconnect(document_, nullptr, this, nullptr);
    }
    document_ = document;
    if (document_) {
        // Every edit, undo and redo, another song, and the caret moving to
        // another track.
        connect(document_, &ScoreDocument::songChanged, this, &EffectChainEditor::sync);
        connect(document_, &ScoreDocument::songReplaced, this, &EffectChainEditor::sync);
        connect(document_, &ScoreDocument::caretChanged, this, &EffectChainEditor::sync);
    }
    emit documentChanged();
    sync();
}

void EffectChainEditor::setChain(const QString& chain) {
    const QString known = busNamed(chain) ? chain : QStringLiteral("track");
    if (chain_ == known) {
        return;
    }
    chain_ = known;
    emit chainChanged();
    if (openId_ != 0) {
        emit viewChanged();
    }
    sync();
}

int EffectChainEditor::track() const noexcept {
    return place_ && place_->track ? static_cast<int>(*place_->track) : -1;
}

void EffectChainEditor::setCurrent(int current) {
    const int chosen = rows_.empty() ? -1 : std::clamp(current, -1, count() - 1);
    currentId_ = chosen < 0 ? 0 : rows_[static_cast<std::size_t>(chosen)].id;
    if (current_ != chosen) {
        current_ = chosen;
        emit currentChanged();
    }
}

bool EffectChainEditor::currentBypassed() const noexcept {
    return current_ >= 0 && current_ < count() &&
           rows_[static_cast<std::size_t>(current_)].bypassed;
}

QString EffectChainEditor::currentName() const {
    const std::optional<Row> row = currentRow();
    return row ? formatEffectName(row->kind) : QString();
}

std::optional<EffectChainEditor::Row> EffectChainEditor::currentRow() const {
    if (current_ < 0 || current_ >= count()) {
        return std::nullopt;
    }
    return rows_[static_cast<std::size_t>(current_)];
}

QVariantList EffectChainEditor::kinds() {
    QVariantList kinds;
    kinds.reserve(static_cast<qsizetype>(kMenuOrder.size()));
    for (const core::EffectKind kind : kMenuOrder) {
        kinds.push_back(QVariantMap{
            {QStringLiteral("kind"), QString::fromUtf8(core::nameOf(kind))},
            {QStringLiteral("name"), formatEffectName(kind)},
        });
    }
    return kinds;
}

std::optional<core::ChainPlace> EffectChainEditor::placeNow() const {
    const core::Song* song = document_ ? document_->editedSong() : nullptr;
    if (song == nullptr) {
        return std::nullopt;
    }
    if (const std::optional<core::Bus> bus = busNamed(chain_)) {
        return core::ChainPlace::ofBus(*bus);
    }
    const int track = document_->caretTrack();
    if (track < 0 || static_cast<std::size_t>(track) >= song->trackCount()) {
        return std::nullopt;
    }
    return core::ChainPlace::ofTrack(static_cast<std::size_t>(track));
}

const std::vector<core::Effect>* EffectChainEditor::effects() const {
    const core::Song* song = document_ ? document_->editedSong() : nullptr;
    return song != nullptr && place_ ? &song->effects(*place_) : nullptr;
}

void EffectChainEditor::sync() {
    const std::optional<core::ChainPlace> place = placeNow();
    std::vector<Row> rows;
    if (place) {
        const core::Song& song = *document_->editedSong();
        const std::vector<core::Effect>& chain = song.effects(*place);
        rows.reserve(chain.size());
        for (const core::Effect& effect : chain) {
            rows.push_back(Row{.id = effect.id,
                               .kind = effect.kind,
                               .bypassed = effect.bypassed,
                               .moves = !effect.changes.empty(),
                               .audible = core::changesSound(effect)});
        }
    }
    const bool placeMoved = place != place_;
    const bool countMoved = rows.size() != rows_.size();
    // The open effect taken out of the chain shown closes its view.
    const bool openGone = !placeMoved && openId_ != 0 &&
                          std::ranges::find(rows_, openId_, &Row::id) != rows_.end() &&
                          std::ranges::find(rows, openId_, &Row::id) == rows.end();
    const std::optional<Row> currentWas = currentRow();
    const int currentAt = current_;
    if (placeMoved) {
        // Another chain: its cards are made afresh.
        beginResetModel();
        place_ = place;
        rows_ = std::move(rows);
        endResetModel();
        current_ = -1;
        currentId_ = 0;
        emit placeChanged();
        emit currentChanged();
    } else if (rows.size() == rows_.size() + 1 || rows.size() + 1 == rows_.size()) {
        // An effect added or taken away, as an edit, an undo or a redo does:
        // the cards on either side stay.
        const bool added = rows.size() > rows_.size();
        const std::vector<Row>& longer = added ? rows : rows_;
        const std::vector<Row>& shorter = added ? rows_ : rows;
        std::size_t at = 0;
        while (at < shorter.size() && shorter[at] == longer[at]) {
            ++at;
        }
        const bool one =
            std::equal(shorter.begin() + static_cast<std::ptrdiff_t>(at), shorter.end(),
                       longer.begin() + static_cast<std::ptrdiff_t>(at) + 1);
        const auto row = static_cast<int>(at);
        if (!one) {
            beginResetModel();
            rows_ = std::move(rows);
            endResetModel();
        } else if (added) {
            beginInsertRows({}, row, row);
            rows_ = std::move(rows);
            endInsertRows();
        } else {
            beginRemoveRows({}, row, row);
            rows_ = std::move(rows);
            endRemoveRows();
        }
    } else if (countMoved) {
        beginResetModel();
        rows_ = std::move(rows);
        endResetModel();
    } else {
        syncSameCount(std::move(rows));
    }
    if (countMoved) {
        emit countChanged();
    }
    if (openGone) {
        openId_ = 0;
        emit viewChanged();
    }
    syncOpen(placeMoved);
    if (placeMoved) {
        return;
    }
    // The current card stays on its effect wherever it went (ADR-0415); with
    // its effect gone, on the one that took its place, or the last.
    const auto found = std::ranges::find(rows_, currentId_, &Row::id);
    if (currentId_ != 0 && found != rows_.end()) {
        current_ = static_cast<int>(found - rows_.begin());
    } else {
        current_ = std::min(current_, count() - 1);
        currentId_ = current_ < 0 ? 0 : rows_[static_cast<std::size_t>(current_)].id;
    }
    if (current_ != currentAt || currentRow() != currentWas) {
        emit currentChanged(); // it moved, turned off or on, or another took its place
    }
}

void EffectChainEditor::syncSameCount(std::vector<Row> rows) {
    // One effect moved, as a move, its undo or its redo does: the rows
    // between its two places shift by one.
    std::size_t first = 0;
    while (first < rows.size() && rows[first].id == rows_[first].id) {
        ++first;
    }
    if (first < rows.size()) {
        std::size_t last = rows.size() - 1;
        while (rows[last].id == rows_[last].id) {
            --last;
        }
        const auto sameIds = [](auto a, auto b, auto end) {
            return std::equal(a, end, b, [](const Row& x, const Row& y) { return x.id == y.id; });
        };
        const auto begin = rows_.begin();
        const auto at = rows.begin();
        const auto from = static_cast<std::ptrdiff_t>(first);
        const auto to = static_cast<std::ptrdiff_t>(last);
        // Moved later: the old first now last; moved earlier: the old last now first.
        const bool later = rows[last].id == rows_[first].id &&
                           sameIds(begin + from + 1, at + from, begin + to + 1);
        const bool earlier =
            rows[first].id == rows_[last].id && sameIds(begin + from, at + from + 1, begin + to);
        if (later || earlier) {
            const int source = static_cast<int>(later ? first : last);
            const int destination = static_cast<int>(later ? last + 1 : first);
            beginMoveRows({}, source, source, {}, destination);
            if (later) {
                std::rotate(begin + from, begin + from + 1, begin + to + 1);
            } else {
                std::rotate(begin + from, begin + to, begin + to + 1);
            }
            endMoveRows();
        } else {
            beginResetModel();
            rows_ = std::move(rows);
            endResetModel();
            return;
        }
    }
    // The rows that differ otherwise (turned off or on, a value) change alone.
    for (std::size_t r = 0; r < rows.size(); ++r) {
        if (rows[r] != rows_[r]) {
            rows_[r] = rows[r];
            const QModelIndex changed = index(static_cast<int>(r));
            emit dataChanged(changed, changed);
        }
    }
}

template <typename Make>
bool EffectChainEditor::edit(Make make) {
    if (!document_ || !place_ || document_->editedSong() == nullptr) {
        return false;
    }
    std::unique_ptr<core::Command> command;
    try {
        command = make(*document_->editedSong(), *place_);
    } catch (const std::exception& refused) {
        document_->refuse(QString::fromUtf8(refused.what()));
        return false;
    }
    return command && document_->executeEdit(std::move(command));
}

bool EffectChainEditor::add(const QString& kind, int at) {
    const std::optional<core::EffectKind> made =
        core::parseName<core::EffectKind>(kind.toStdString());
    if (!made) {
        return false;
    }
    if (full()) {
        if (document_) {
            document_->refuse(tr("A chain holds %n effects at most.", "", most()));
        }
        return false;
    }
    const std::optional<std::size_t> before =
        at >= 0 && at < count() ? std::optional<std::size_t>(static_cast<std::size_t>(at))
                                : std::nullopt;
    const bool added = edit([&](const core::Song& song, core::ChainPlace place) {
        return core::addEffect(song, place, *made, before);
    });
    if (added) {
        setCurrent(before ? at : count() - 1);
    }
    return added;
}

void EffectChainEditor::remove(int index) {
    if (index < 0 || index >= count()) {
        return;
    }
    // The current card stays on its effect (sync()); the one taken out
    // leaves the effect after it current, or the one before at the end.
    edit([&](const core::Song& song, core::ChainPlace place) {
        return core::removeEffect(song, place, static_cast<std::size_t>(index));
    });
}

void EffectChainEditor::move(int from, int to) {
    if (from < 0 || from >= count() || to < 0 || to >= count() || from == to) {
        return;
    }
    // The current card stays on its effect, wherever the move leaves it
    // (sync()).
    edit([&](const core::Song& song, core::ChainPlace place) {
        return core::moveEffect(song, place, static_cast<std::size_t>(from),
                                static_cast<std::size_t>(to));
    });
}

void EffectChainEditor::setBypassed(int index, bool bypassed) {
    if (index < 0 || index >= count()) {
        return;
    }
    edit([&](const core::Song& song, core::ChainPlace place) {
        return core::bypassEffect(song, place, static_cast<std::size_t>(index), bypassed);
    });
}

void EffectChainEditor::setValue(int index, const QString& parameter, double value) {
    if (index < 0 || index >= count()) {
        return;
    }
    const std::optional<std::size_t> found =
        core::parameterIndex(rows_[static_cast<std::size_t>(index)].kind, parameter.toStdString());
    if (!found) {
        return;
    }
    edit([&](const core::Song& song, core::ChainPlace place) {
        return core::setEffectParameter(song, place, static_cast<std::size_t>(index), *found,
                                        value);
    });
}

// ---- The full view (ADR-0413) ----------------------------------------------

void EffectChainEditor::setOpenId(int id) {
    const core::EffectId wanted = id > 0 ? static_cast<core::EffectId>(id) : 0;
    if (openId_ == wanted) {
        return;
    }
    openId_ = wanted;
    emit viewChanged();
    syncOpen(true);
}

int EffectChainEditor::open() const noexcept {
    if (openId_ == 0) {
        return -1;
    }
    const auto found = std::ranges::find(rows_, openId_, &Row::id);
    return found == rows_.end() ? -1 : static_cast<int>(found - rows_.begin());
}

const core::Effect* EffectChainEditor::openEffect() const {
    const std::vector<core::Effect>* chain = effects();
    const int at = open();
    return chain != nullptr && at >= 0 && static_cast<std::size_t>(at) < chain->size()
               ? &(*chain)[static_cast<std::size_t>(at)]
               : nullptr;
}

const core::EffectParameter* EffectChainEditor::openParameter(int parameter) const {
    if (!openKind_ || parameter < 0) {
        return nullptr;
    }
    const std::span<const core::EffectParameter> parameters = core::effectParameters(*openKind_);
    return static_cast<std::size_t>(parameter) < parameters.size()
               ? &parameters[static_cast<std::size_t>(parameter)]
               : nullptr;
}

QString EffectChainEditor::openKind() const {
    return openKind_ ? QString::fromUtf8(core::nameOf(*openKind_)) : QString();
}

QString EffectChainEditor::openName() const {
    return openKind_ ? formatEffectName(*openKind_) : QString();
}

bool EffectChainEditor::openBypassed() const {
    return openBypassed_;
}

bool EffectChainEditor::openAtDefaults() const {
    const core::Effect* effect = openEffect();
    return effect == nullptr || core::effectAtDefaults(*effect);
}

void EffectChainEditor::syncOpen(bool chainShown) {
    const core::Effect* effect = openEffect();
    const std::optional<core::EffectKind> kind =
        effect != nullptr ? std::optional<core::EffectKind>(effect->kind) : std::nullopt;
    bool reopened = chainShown;
    if (kind != openKind_) {
        openKind_ = kind;
        openSections_.clear();
        if (kind) {
            const std::span<const core::EffectParameter> parameters = core::effectParameters(*kind);
            for (const EffectSection& section : effectSections(*kind)) {
                QVariantList shown;
                shown.reserve(static_cast<qsizetype>(section.parameters.size()));
                for (const std::size_t p : section.parameters) {
                    const core::EffectParameter& parameter = parameters[p];
                    QStringList choices;
                    for (std::size_t c = 0; c < parameter.choices.size(); ++c) {
                        choices.push_back(formatEffectValue(parameter, static_cast<double>(c)));
                    }
                    const bool discrete = parameter.unit == core::ParameterUnit::Switch ||
                                          parameter.unit == core::ParameterUnit::Choice;
                    shown.push_back(QVariantMap{
                        {QStringLiteral("place"), static_cast<int>(p)},
                        {QStringLiteral("name"), formatEffectParamName(*kind, p)},
                        {QStringLiteral("unit"), QString::fromUtf8(core::nameOf(parameter.unit))},
                        {QStringLiteral("min"), parameter.min},
                        {QStringLiteral("max"), parameter.max},
                        {QStringLiteral("initial"), parameter.initial},
                        {QStringLiteral("choices"), choices},
                        {QStringLiteral("steps"),
                         discrete ? static_cast<int>(parameter.max - parameter.min) + 1 : 0},
                    });
                }
                openSections_.push_back(QVariantMap{
                    {QStringLiteral("title"), section.title},
                    {QStringLiteral("expert"), section.expert},
                    {QStringLiteral("group"), section.group},
                    {QStringLiteral("parameters"), shown},
                });
            }
        }
        reopened = true;
    }
    QVariantList values;
    if (effect != nullptr) {
        values.reserve(static_cast<qsizetype>(effect->values.size()));
        for (const double value : effect->values) {
            values.push_back(value);
        }
    }
    const bool bypassed = effect != nullptr && effect->bypassed;
    if (reopened) {
        emit openChanged();
    }
    if (reopened || values != openValues_ || bypassed != openBypassed_) {
        openValues_ = std::move(values);
        openBypassed_ = bypassed;
        emit openValuesChanged();
    }
}

QString EffectChainEditor::view() const {
    return openId_ == 0 ? QString() : QStringLiteral("%1:%2").arg(chain_).arg(openId_);
}

void EffectChainEditor::setView(const QString& view) {
    const qsizetype colon = view.lastIndexOf(QLatin1Char(':'));
    bool number = false;
    const uint id = colon > 0 ? view.mid(colon + 1).toUInt(&number) : 0U;
    if (!number || id == 0 || id > core::kMaxEffectId) {
        setOpenId(0);
        return;
    }
    setChain(view.left(colon));
    setOpenId(static_cast<int>(id));
}

QString EffectChainEditor::formatValue(int parameter, double value) const {
    const core::EffectParameter* spec = openParameter(parameter);
    return spec != nullptr ? formatEffectValue(*spec, value) : QString();
}

double EffectChainEditor::parseValue(int parameter, const QString& text) const {
    const core::EffectParameter* spec = openParameter(parameter);
    if (spec == nullptr) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    core::ValueReading reading;
    if (const core::Song* song = document_ ? document_->editedSong() : nullptr;
        song != nullptr && song->measureCount() > 0) {
        const auto measure = std::min(static_cast<std::size_t>(std::max(0, document_->caretMeasure())),
                                      song->measureCount() - 1);
        reading.secondsPerWhole = song->tempoAt(measure).secondsFor(core::Fraction(1));
    }
    const std::optional<double> read = parseEffectValue(*spec, text, reading);
    return read ? *read : std::numeric_limits<double>::quiet_NaN();
}

double EffectChainEditor::share(int parameter, double value) const {
    const core::EffectParameter* spec = openParameter(parameter);
    return spec != nullptr ? effectShare(*spec, value) : 0.0;
}

double EffectChainEditor::valueAt(int parameter, double share) const {
    const core::EffectParameter* spec = openParameter(parameter);
    return spec != nullptr ? effectValueAt(*spec, share) : 0.0;
}

bool EffectChainEditor::preview(int parameter, double value) {
    const core::EffectParameter* spec = openParameter(parameter);
    if (spec == nullptr || !place_ || !document_ || openEffect() == nullptr) {
        return false;
    }
    document_->previewEffect({.place = *place_,
                              .id = openId_,
                              .parameter = static_cast<std::size_t>(parameter),
                              .value = effectLaneClampValue(*spec, value)});
    return true;
}

void EffectChainEditor::endPreview(int parameter) {
    const core::Effect* effect = openEffect();
    if (effect != nullptr && parameter >= 0 &&
        static_cast<std::size_t>(parameter) < effect->values.size()) {
        preview(parameter, effect->values[static_cast<std::size_t>(parameter)]);
    }
}

void EffectChainEditor::commit(int parameter, double value) {
    const core::EffectParameter* spec = openParameter(parameter);
    const int at = open();
    if (spec == nullptr || at < 0 || std::isnan(value)) {
        return;
    }
    const double kept = effectLaneClampValue(*spec, value);
    if (!edit([&](const core::Song& song, core::ChainPlace place) {
            return core::setEffectParameter(song, place, static_cast<std::size_t>(at),
                                            static_cast<std::size_t>(parameter), kept);
        })) {
        // Nothing changed (the drag came back where it started) or it was
        // refused: playback hears the song's value again.
        endPreview(parameter);
    }
}

void EffectChainEditor::setOpenBypassed(bool bypassed) {
    if (const int at = open(); at >= 0) {
        setBypassed(at, bypassed);
    }
}

std::vector<std::size_t> EffectChainEditor::sectionPlaces(int section) const {
    std::vector<std::size_t> places;
    if (section < 0 || section >= openSections_.size()) {
        return places;
    }
    const QVariantList parameters =
        openSections_[section].toMap().value(QStringLiteral("parameters")).toList();
    places.reserve(static_cast<std::size_t>(parameters.size()));
    for (const QVariant& parameter : parameters) {
        places.push_back(
            static_cast<std::size_t>(parameter.toMap().value(QStringLiteral("place")).toInt()));
    }
    return places;
}

void EffectChainEditor::resetOpen() {
    if (const int at = open(); at >= 0) {
        edit([&](const core::Song& song, core::ChainPlace place) {
            return core::resetEffect(song, place, static_cast<std::size_t>(at));
        });
    }
}

bool EffectChainEditor::sectionAtDefaults(int section) const {
    const core::Effect* effect = openEffect();
    const std::vector<std::size_t> places = sectionPlaces(section);
    return effect == nullptr || places.empty() || core::effectAtDefaults(*effect, places);
}

void EffectChainEditor::resetSection(int section) {
    const int at = open();
    const std::vector<std::size_t> places = sectionPlaces(section);
    if (at >= 0 && !places.empty()) {
        edit([&](const core::Song& song, core::ChainPlace place) {
            return core::resetEffect(song, place, static_cast<std::size_t>(at), places);
        });
    }
}

int EffectChainEditor::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : count();
}

QVariant EffectChainEditor::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= count()) {
        return {};
    }
    const Row& row = rows_[static_cast<std::size_t>(index.row())];
    switch (role) {
    case KindRole:
        return QString::fromUtf8(core::nameOf(row.kind));
    case NameRole:
    case Qt::DisplayRole:
        return formatEffectName(row.kind);
    case BypassedRole:
        return row.bypassed;
    case MovesRole:
        return row.moves;
    case AudibleRole:
        return row.audible;
    case EffectIdRole:
        return static_cast<int>(row.id);
    default:
        return {};
    }
}

QHash<int, QByteArray> EffectChainEditor::roleNames() const {
    return {
        {KindRole, "kind"},   {NameRole, "name"},       {BypassedRole, "bypassed"},
        {MovesRole, "moves"}, {AudibleRole, "audible"}, {EffectIdRole, "effectId"},
    };
}

} // namespace ghostnote::app
