// SPDX-License-Identifier: AGPL-3.0-or-later
#include "song_outline.hpp"

#include "score_common.hpp"
#include "tempo_map_model.hpp"
#include <QStringList>

#include <algorithm>
#include <iterator>
#include <optional>
#include <ranges>
#include <utility>

namespace ghostnote::app {
namespace {

/// A tempo as text writes it: "♩ = 126", "♪. = 90". Text has no signs for the
/// other beat units: they go as a fraction of the whole note, "1/2 = 60".
QString tempoText(const core::Tempo& tempo) {
    const core::Duration unit = tempo.beatUnit();
    const core::Fraction plain = core::Duration(unit.value()).length();
    QString sign = plain == core::Fraction(1, 4) ? QStringLiteral("♩")
                   : plain == core::Fraction(1, 8)
                       ? QStringLiteral("♪")
                       : QStringLiteral("%1/%2")
                             .arg(static_cast<qlonglong>(plain.numerator()))
                             .arg(static_cast<qlonglong>(plain.denominator()));
    sign += QString(unit.dots(), u'.');
    return QStringLiteral("%1 = %2").arg(sign, formatTempoBpm(tempo.bpm()));
}

QString musicalKeyName(const core::KeySignature& key) {
    // Only the tonic, before the space, has signs: "Bb minor".
    QString name = keyName(key);
    if (name.size() > 1 && (name[1] == u'#' || name[1] == u'b')) {
        name[1] = name[1] == u'#' ? u'♯' : u'♭';
    }
    return name;
}

QString changesOf(const core::OutlineRow& row) {
    QStringList changes;
    if (row.tempo) {
        changes.append(tempoText(*row.tempo));
    }
    if (row.time) {
        changes.append(qstring(row.time->toString()));
    }
    if (row.key) {
        changes.append(musicalKeyName(*row.key));
    }
    return changes.join(QStringLiteral(" · "));
}

/// The number of the first measure where `what` changes, 0 for none.
template <typename Value>
int firstChange(const std::vector<core::OutlineRow>& rows,
                std::optional<Value> core::OutlineRow::* what) {
    const auto row = std::ranges::find_if(rows, [what](const core::OutlineRow& each) {
        return each.measure > 0 && (each.*what).has_value();
    });
    return row == rows.end() ? 0 : static_cast<int>(row->measure) + 1;
}

} // namespace

SongOutlineModel::SongOutlineModel(QObject* parent) : QAbstractListModel(parent) {}

void SongOutlineModel::setDocument(ScoreDocument* document) {
    if (document == document_) {
        return;
    }
    if (document_) {
        disconnect(document_, nullptr, this, nullptr);
    }
    document_ = document;
    if (document_) {
        connect(document_, &ScoreDocument::songReplaced, this, [this] { setNaming(-1); });
        connect(document_, &ScoreDocument::songChanged, this, &SongOutlineModel::refresh);
        connect(document_, &ScoreDocument::caretChanged, this, &SongOutlineModel::follow);
    }
    emit documentChanged();
    setNaming(-1);
    refresh();
}

int SongOutlineModel::sections() const noexcept {
    return static_cast<int>(std::ranges::count_if(rows_, [this](const core::OutlineRow& row) {
        return !row.section.empty() || static_cast<int>(row.measure) == naming_;
    }));
}

void SongOutlineModel::setNaming(int measure) {
    if (measure == naming_) {
        return;
    }
    naming_ = measure;
    refresh();
    emit namingChanged();
    emit rowsChanged(); // sections() counts the one being named
}

int SongOutlineModel::tempoUntil() const noexcept {
    return firstChange(rows_, &core::OutlineRow::tempo);
}

int SongOutlineModel::timeUntil() const noexcept {
    return firstChange(rows_, &core::OutlineRow::time);
}

int SongOutlineModel::keyUntil() const noexcept {
    return firstChange(rows_, &core::OutlineRow::key);
}

QString SongOutlineModel::keyName(int fifths, bool minor) {
    constexpr int kMost = core::KeySignature::kMaxFifths;
    return musicalKeyName(core::KeySignature(std::clamp(fifths, -kMost, kMost),
                                             minor ? core::KeyMode::Minor : core::KeyMode::Major));
}

int SongOutlineModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : count();
}

QVariant SongOutlineModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= count()) {
        return {};
    }
    const core::OutlineRow& row = rows_[static_cast<std::size_t>(index.row())];
    switch (role) {
    case MeasureRole:
        return static_cast<int>(row.measure);
    case LastRole:
        return static_cast<int>(row.last);
    case Qt::DisplayRole:
    case NameRole:
        return qstring(row.section);
    case ChangesRole:
        return changesOf(row);
    default:
        return {};
    }
}

QHash<int, QByteArray> SongOutlineModel::roleNames() const {
    return {{MeasureRole, QByteArrayLiteral("measure")},
            {LastRole, QByteArrayLiteral("last")},
            {NameRole, QByteArrayLiteral("name")},
            {ChangesRole, QByteArrayLiteral("changes")}};
}

void SongOutlineModel::refresh() {
    std::vector<core::OutlineRow> rows;
    QString beat = beatUnitSymbol(4, false);
    if (const auto song = document_ ? document_->song() : nullptr) {
        if (song->measureCount() > 0) {
            const core::Duration unit = song->tempoAt(0).beatUnit();
            const auto denominator = core::Duration(unit.value()).length().denominator();
            beat = beatUnitSymbol(static_cast<int>(denominator), unit.dots() > 0);
        }
        rows = core::songOutline(*song);
        const auto draft = static_cast<std::size_t>(std::max(naming_, 0));
        const auto after = std::ranges::lower_bound(rows, draft, {}, &core::OutlineRow::measure);
        if (naming_ >= 0 && draft < song->measureCount() &&
            (after == rows.end() || after->measure != draft)) {
            rows.insert(after, core::OutlineRow{.measure = draft, .last = draft});
        }
    }
    if (rows != rows_) {
        // Only the rows between the first and the last that differ.
        const auto [oldFrom, newFrom] = std::ranges::mismatch(rows_, rows);
        const auto from = static_cast<int>(std::distance(rows_.begin(), oldFrom));
        const auto [oldTo, newTo] =
            std::ranges::mismatch(std::ranges::subrange(oldFrom, rows_.end()) | std::views::reverse,
                                  std::ranges::subrange(newFrom, rows.end()) | std::views::reverse);
        const auto before = static_cast<int>(std::distance(oldFrom, oldTo.base()));
        const auto now = static_cast<int>(std::distance(newFrom, newTo.base()));
        const int kept = std::min(before, now);
        if (before > now) {
            beginRemoveRows({}, from + kept, from + before - 1);
            rows_ = std::move(rows);
            endRemoveRows();
        } else if (now > before) {
            beginInsertRows({}, from + kept, from + now - 1);
            rows_ = std::move(rows);
            endInsertRows();
        } else {
            rows_ = std::move(rows);
        }
        if (kept > 0) {
            emit dataChanged(index(from), index(from + kept - 1));
        }
        emit rowsChanged();
    }
    if (beat != startBeat_) {
        startBeat_ = std::move(beat);
        emit startBeatChanged();
    }
    follow();
}

void SongOutlineModel::follow() {
    int here = -1;
    bool starts = false;
    if (document_ && document_->song()) {
        const auto measure = static_cast<std::size_t>(std::max(document_->caretMeasure(), 0));
        const auto after = std::ranges::upper_bound(rows_, measure, {}, &core::OutlineRow::measure);
        here = static_cast<int>(std::distance(rows_.begin(), after)) - 1;
        starts =
            here >= 0 && std::prev(after)->measure == measure && !std::prev(after)->section.empty();
    }
    if (here != here_ || starts != startsHere_) {
        here_ = here;
        startsHere_ = starts;
        emit hereChanged();
    }
}

} // namespace ghostnote::app
