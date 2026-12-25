// SPDX-License-Identifier: AGPL-3.0-or-later
#include "rig_strip_model.hpp"

#include <QVariantList>
#include <QVariantMap>

#include <algorithm>
#include <cstddef>
#include <limits>
#include <utility>

namespace ghostnote::app {

namespace {

// Whether the entry holds a block whose place in the rig is between `first`
// and `last`.
bool touches(const StripEntry& entry, std::size_t first, std::size_t last) {
    const auto within = [&](std::size_t place) {
        return place >= first && place <= last;
    };
    if (!entry.parallel()) {
        return within(entry.block);
    }
    if (std::ranges::any_of(entry.routers, within)) {
        return true;
    }
    return std::ranges::any_of(entry.paths, [&](const std::vector<std::size_t>& path) {
        return std::ranges::any_of(path, within);
    });
}

} // namespace

RigStripModel::RigStripModel(EffectEditor* editor, StripSection which, QObject* parent)
    : QAbstractListModel(parent), editor_(editor), section_(which) {
    // The entries only say places: another rig of the same shape has the same.
    connect(editor, &QAbstractItemModel::modelReset, this, [this] { stale_ = true; });
    // The editor tells of the rows a block put in moved on, not of its own.
    connect(editor, &QAbstractItemModel::rowsInserted, this,
            [this](const QModelIndex&, int first, int last) { rowsChanged(first, last); });
}

void RigStripModel::take(std::vector<StripEntry> entries, bool vacant) {
    if (vacant != vacant_) {
        vacant_ = vacant;
        emit vacantChanged();
    }
    if (!std::exchange(stale_, false) && entries == entries_) {
        return;
    }
    const bool counted = entries.size() != entries_.size();
    beginResetModel();
    entries_ = std::move(entries);
    endResetModel();
    if (counted) {
        emit countChanged();
    }
}

void RigStripModel::rowsChanged(int first, int last) {
    if (first < 0 || last < first) {
        return;
    }
    // An entry naming a place the editor no longer has waits for take().
    const auto rows = static_cast<std::size_t>(editor_->rowCount());
    for (std::size_t at = 0; at < entries_.size(); ++at) {
        if (touches(entries_[at], static_cast<std::size_t>(first),
                    static_cast<std::size_t>(last)) &&
            !touches(entries_[at], rows, std::numeric_limits<std::size_t>::max())) {
            const QModelIndex changed = index(static_cast<int>(at));
            emit dataChanged(changed, changed);
        }
    }
}

const StripEntry* RigStripModel::entry(int at) const noexcept {
    return at >= 0 && static_cast<std::size_t>(at) < entries_.size()
               ? &entries_[static_cast<std::size_t>(at)]
               : nullptr;
}

int RigStripModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : count();
}

QVariantMap RigStripModel::blockOf(std::size_t row) const {
    const QModelIndex at = editor_->index(static_cast<int>(row));
    return QVariantMap{
        {QStringLiteral("row"), static_cast<int>(row)},
        {QStringLiteral("kind"), editor_->data(at, EffectEditor::KindRole)},
        {QStringLiteral("name"), editor_->data(at, EffectEditor::NameRole)},
        {QStringLiteral("bypassed"), editor_->data(at, EffectEditor::BypassedRole)},
        {QStringLiteral("effectId"), editor_->data(at, EffectEditor::EffectIdRole)},
    };
}

QVariant RigStripModel::data(const QModelIndex& index, int role) const {
    const StripEntry* held = index.isValid() ? entry(index.row()) : nullptr;
    if (held == nullptr) {
        return {};
    }
    switch (role) {
    case TypeRole:
        return held->parallel() ? QStringLiteral("paths") : QStringLiteral("card");
    case PathsRole: {
        QVariantList paths;
        for (const std::vector<std::size_t>& path : held->paths) {
            QVariantList blocks;
            for (const std::size_t row : path) {
                blocks.push_back(blockOf(row));
            }
            paths.push_back(blocks);
        }
        return paths;
    }
    case RoutersRole: {
        QVariantList routers;
        for (const std::size_t row : held->routers) {
            routers.push_back(blockOf(row));
        }
        return routers;
    }
    case EffectEditor::RowRole:
        return static_cast<int>(held->first());
    default:
        // A stretch reads as its first block, so that a delegate's roles have
        // values of their types.
        return editor_->data(editor_->index(static_cast<int>(held->first())), role);
    }
}

QHash<int, QByteArray> RigStripModel::roleNames() const {
    QHash<int, QByteArray> names = editor_->roleNames();
    names.insert(TypeRole, "type");
    names.insert(PathsRole, "paths");
    names.insert(RoutersRole, "routers");
    return names;
}

} // namespace ghostnote::app
