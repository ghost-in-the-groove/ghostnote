// SPDX-License-Identifier: AGPL-3.0-or-later
#include "effect_chain_editor.hpp"

#include <ghostnote/core/names.hpp>
#include <ghostnote/core/song.hpp>

#include "mix_lane.hpp"
#include <QVariantMap>

#include <algorithm>
#include <array>
#include <cstddef>
#include <exception>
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
// A cabinet sits only in a rig (core::onlyInRig()), never in a chain.
static_assert(kMenuOrder.size() + 1 == core::kEnumCount<core::EffectKind>,
              "every kind of effect a chain takes is offered");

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
