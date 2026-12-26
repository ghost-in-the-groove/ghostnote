// SPDX-License-Identifier: AGPL-3.0-or-later
// The rows a search shows, as a list model that changes only what a letter
// typed changes.
#pragma once

#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QModelIndex>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

namespace ghostnote::app {

/// A list of maps made in QML, each a row's `modelData`. A list given to a view
/// as its model makes every row it shows again each time it changes; here the
/// rows that stay keep their items, and the view may use again those of the
/// rows that go (`reuseItems`).
class FoundRows : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QVariantList rows READ rows WRITE setRows NOTIFY rowsChanged)
    /// The member that tells a row from the others, which keeps its item while
    /// it is among them. Empty, each place keeps its item, whatever its row is.
    Q_PROPERTY(QString key MEMBER key_)

public:
    enum Roles {
        ModelDataRole = Qt::UserRole + 1,
        /// The row's own `group`, for the sections of a ListView.
        GroupRole,
    };

    explicit FoundRows(QObject* parent = nullptr) : QAbstractListModel(parent) {}

    [[nodiscard]] const QVariantList& rows() const noexcept { return rows_; }
    void setRows(const QVariantList& rows);

    [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index,
                                int role = Qt::DisplayRole) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

signals:
    void rowsChanged();
    /// Rows came, went or changed places: a view goes back to its start.
    void placesChanged();

private:
    [[nodiscard]] QStringList keysOf(const QVariantList& rows) const;
    void drop(qsizetype row);

    QString key_;
    QVariantList rows_;
    QStringList keys_; // each row's, in order
    QVariant dropped_; // the last row that went
};

} // namespace ghostnote::app
