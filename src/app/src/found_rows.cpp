// SPDX-License-Identifier: AGPL-3.0-or-later
#include "found_rows.hpp"

#include <QSet>
#include <QVariantMap>

#include <algorithm>

namespace ghostnote::app {

QStringList FoundRows::keysOf(const QVariantList& rows) const {
    QStringList keys;
    keys.reserve(rows.size());
    for (const QVariant& row : rows) {
        keys.append(key_.isEmpty() ? QString::number(keys.size())
                                   : row.toMap().value(key_).toString());
    }
    return keys;
}

// One at a time: the item of a row that goes reads its data once more, without
// an index, and has to find its own.
void FoundRows::drop(qsizetype row) {
    beginRemoveRows({}, static_cast<int>(row), static_cast<int>(row));
    dropped_ = rows_.takeAt(row);
    keys_.removeAt(row);
    endRemoveRows();
}

void FoundRows::setRows(const QVariantList& rows) {
    if (rows == rows_) {
        return;
    }
    const QStringList keys = keysOf(rows);
    const bool moves = keys != keys_;
    const QSet<QString> wanted(keys.begin(), keys.end());
    for (qsizetype row = keys_.size() - 1; row >= 0; --row) {
        if (!wanted.contains(keys_[row])) {
            drop(row);
        }
    }
    // What is left goes to its place, and the new rows between.
    const QSet<QString> kept(keys_.begin(), keys_.end());
    qsizetype changedFrom = rows.size();
    qsizetype changedTo = -1;
    for (qsizetype at = 0; at < rows.size(); ++at) {
        const qsizetype was = kept.contains(keys[at]) ? keys_.indexOf(keys[at], at) : -1;
        if (was < 0) {
            qsizetype to = at + 1;
            while (to < rows.size() && !kept.contains(keys[to])) {
                ++to;
            }
            beginInsertRows({}, static_cast<int>(at), static_cast<int>(to) - 1);
            rows_ = rows_.first(at) + rows.sliced(at, to - at) + rows_.sliced(at);
            keys_ = keys_.first(at) + keys.sliced(at, to - at) + keys_.sliced(at);
            endInsertRows();
            at = to - 1;
            continue;
        }
        if (was != at) {
            beginMoveRows({}, static_cast<int>(was), static_cast<int>(was), {},
                          static_cast<int>(at));
            rows_.move(was, at);
            keys_.move(was, at);
            endMoveRows();
        }
        if (rows_[at] != rows[at]) {
            rows_[at] = rows[at];
            changedFrom = std::min(changedFrom, at);
            changedTo = at;
        }
    }
    while (keys_.size() > rows.size()) { // a key two rows had
        drop(keys_.size() - 1);
    }
    if (changedFrom <= changedTo) {
        emit dataChanged(index(static_cast<int>(changedFrom)), index(static_cast<int>(changedTo)));
    }
    emit rowsChanged();
    if (moves) {
        emit placesChanged();
    }
}

int FoundRows::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(rows_.size());
}

QVariant FoundRows::data(const QModelIndex& index, int role) const {
    const QVariant& row = index.isValid() ? rows_[index.row()] : dropped_;
    return role == ModelDataRole ? row
           : role == GroupRole   ? row.toMap().value(QStringLiteral("group"))
                                 : QVariant();
}

QHash<int, QByteArray> FoundRows::roleNames() const {
    return {{ModelDataRole, "modelData"}, {GroupRole, "group"}};
}

} // namespace ghostnote::app
