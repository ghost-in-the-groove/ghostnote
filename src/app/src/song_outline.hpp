// SPDX-License-Identifier: AGPL-3.0-or-later
// The outline of the song as the song panel lists it (ADR-0499).
#pragma once

#include <ghostnote/core/song_outline.hpp>

#include "score_document.hpp"
#include <QAbstractListModel>
#include <QPointer>
#include <QString>
#include <QtQml/qqmlregistration.h>

#include <vector>

namespace ghostnote::app {

/// The rows of core::songOutline(): each section with what changes where it
/// starts, and each measure between where something changes. An edit that
/// leaves them as they were says nothing, and one that touches a few changes
/// only those, so that the list keeps its rows as the song is written.
/// Measures are 0-based but where a name says "number".
class SongOutlineModel : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ghostnote::app::ScoreDocument* document READ document WRITE setDocument NOTIFY
                   documentChanged)
    Q_PROPERTY(int count READ count NOTIFY rowsChanged)
    /// How many of the rows are sections, the one being named among them.
    Q_PROPERTY(int sections READ sections NOTIFY rowsChanged)
    /// The measure whose section is being named, -1 for none. It has a row
    /// while it is, though no section starts there yet.
    Q_PROPERTY(int naming READ naming WRITE setNaming NOTIFY namingChanged)
    /// The row the caret is in, -1 before the first.
    Q_PROPERTY(int here READ here NOTIFY hereChanged)
    /// Whether a section starts at the caret's measure.
    Q_PROPERTY(bool startsHere READ startsHere NOTIFY hereChanged)
    /// The number of the measure where what the song starts with first
    /// changes, 0 when it never does.
    Q_PROPERTY(int tempoUntil READ tempoUntil NOTIFY rowsChanged)
    Q_PROPERTY(int timeUntil READ timeUntil NOTIFY rowsChanged)
    Q_PROPERTY(int keyUntil READ keyUntil NOTIFY rowsChanged)
    /// The note the tempo the song starts with counts, in the music font.
    Q_PROPERTY(QString startBeat READ startBeat NOTIFY startBeatChanged)

public:
    enum Roles {
        MeasureRole = Qt::UserRole + 1,
        LastRole,
        NameRole,
        /// What changes there, in words: "♩ = 126 · A minor".
        ChangesRole,
    };
    Q_ENUM(Roles)

    explicit SongOutlineModel(QObject* parent = nullptr);

    [[nodiscard]] ScoreDocument* document() const { return document_; }
    void setDocument(ScoreDocument* document);
    [[nodiscard]] int count() const noexcept { return static_cast<int>(rows_.size()); }
    [[nodiscard]] int sections() const noexcept;
    [[nodiscard]] int naming() const noexcept { return naming_; }
    void setNaming(int measure);
    [[nodiscard]] int here() const noexcept { return here_; }
    [[nodiscard]] bool startsHere() const noexcept { return startsHere_; }
    [[nodiscard]] int tempoUntil() const noexcept;
    [[nodiscard]] int timeUntil() const noexcept;
    [[nodiscard]] int keyUntil() const noexcept;
    [[nodiscard]] QString startBeat() const { return startBeat_; }
    /// The name of a key with its signs as music writes them, "F♯ minor".
    Q_INVOKABLE [[nodiscard]] static QString keyName(int fifths, bool minor);

    [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index,
                                int role = Qt::DisplayRole) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

signals:
    void documentChanged();
    void rowsChanged();
    void namingChanged();
    void hereChanged();
    void startBeatChanged();

private:
    void refresh();
    void follow();

    QPointer<ScoreDocument> document_;
    std::vector<core::OutlineRow> rows_;
    int naming_ = -1;
    int here_ = -1;
    bool startsHere_ = false;
    QString startBeat_;
};

} // namespace ghostnote::app
