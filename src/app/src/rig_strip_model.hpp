// SPDX-License-Identifier: AGPL-3.0-or-later
// One section of the Rig tab's strip as a list model (ADR-0441, section 3):
// a row for each of its entries, a block's card or a stretch of paths, read
// from the rig's editor, whose roles it keeps.
#pragma once

#include "effect_editor.hpp"
#include "rig_strip.hpp"
#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QModelIndex>
#include <QVariant>
#include <QtQml/qqmlregistration.h>

#include <vector>

namespace ghostnote::app {

/// The entries of one section of a RigStrip, each a row. A row of a block has
/// the roles of the editor's row of that block (EffectEditor::Role), so a card
/// takes them as it does in a chain, with `row` the block's place in the
/// editor's list; a row of a stretch of paths has those of its first block,
/// and `paths` and `routers` as lists of what each holds.
///
/// The editor tells it the entries each time the rig is read (take()), which
/// resets the model only when they differ or the editor's rows were reset since,
/// and which of the editor's rows changed alone, to tell the views of the rows
/// that read them.
class RigStripModel : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("A RigStripModel is made by a RigEditor")
    /// The section it holds, as StripSection numbers it.
    Q_PROPERTY(int section READ section CONSTANT)
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    /// The section holds none and the rig has nothing of what it is for (an
    /// amp, a cabinet): its place shows empty, saying so.
    Q_PROPERTY(bool vacant READ vacant NOTIFY vacantChanged)

public:
    enum Role : int {
        TypeRole = EffectEditor::RowRole + 1, ///< "card" or "paths"
        PathsRole,   ///< a stretch's paths: lists of maps of `row`, `kind`, `name`, `bypassed`,
                     ///< `effectId`
        RoutersRole, ///< a stretch's routing blocks: maps as in `paths`
    };

    /// Reads `editor`'s rows for the entries of section `section`.
    RigStripModel(EffectEditor* editor, StripSection which, QObject* parent = nullptr);

    [[nodiscard]] int section() const noexcept { return static_cast<int>(section_); }
    [[nodiscard]] int count() const noexcept { return static_cast<int>(entries_.size()); }

    [[nodiscard]] bool vacant() const noexcept { return vacant_; }

    /// The entries it holds now are `entries`, and whether it is `vacant`; the
    /// views are reset when the entries differ from those it held, or stand for
    /// other blocks since the editor's rows were reset.
    void take(std::vector<StripEntry> entries, bool vacant);
    /// The editor's rows `first` to `last` changed alone: the rows of the
    /// entries that read them are told.
    void rowsChanged(int first, int last);

    /// The entry at `at`; null for none.
    [[nodiscard]] const StripEntry* entry(int at) const noexcept;

    [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

signals:
    void countChanged();
    void vacantChanged();

private:
    /// The map a mini card reads for the block at row `row` of the editor.
    [[nodiscard]] QVariantMap blockOf(std::size_t row) const;

    EffectEditor* editor_;
    StripSection section_;
    bool vacant_ = false;
    bool stale_ = false; ///< the editor's rows were reset since take()
    std::vector<StripEntry> entries_;
};

} // namespace ghostnote::app
