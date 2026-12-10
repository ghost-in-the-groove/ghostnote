// SPDX-License-Identifier: AGPL-3.0-or-later
// A chain of mixing effects (ADR-0340) as the lower panel shows and edits it
// (ADR-0413): the caret's track's, the reverb bus's, the delay bus's or the
// master's, one row an effect, in the order the sound goes through them.
#pragma once

#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/mix_effects.hpp>

#include "score_document.hpp"
#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QModelIndex>
#include <QPointer>
#include <QString>
#include <QVariant>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <memory>
#include <optional>
#include <vector>

namespace ghostnote::app {

/// One chain of effects of a document's song, read and edited (ADR-0413): the
/// strip of the lower panel's Effects tab and the commands of Sound ▸ Effects.
///
/// It is a list of the chain's effects whose rows change one by one, so that
/// the card of an effect stays while another is edited. Every edit is one of
/// core's edits of a chain (ADR-0340), one undo step through the document,
/// which hands the edited song to playback (`Player::updateEffects()`). An
/// edit the song refuses (a chain of 16, ADR-0340) says why through the
/// document's editFailed(). Without a document or a song it is empty and its
/// edits do nothing.
class EffectChainEditor : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ghostnote::app::ScoreDocument* document READ document WRITE setDocument NOTIFY
                   documentChanged)
    /// Which chain it shows: "track" (the caret's track's), "reverb",
    /// "delay" or "master".
    Q_PROPERTY(QString chain READ chain WRITE setChain NOTIFY chainChanged)
    /// The track whose chain it shows; -1 for a bus's, or without a song.
    Q_PROPERTY(int track READ track NOTIFY placeChanged)
    /// Whether it shows a chain: a song is open.
    Q_PROPERTY(bool ready READ ready NOTIFY placeChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    /// Whether the chain holds as many effects as one may.
    Q_PROPERTY(bool full READ full NOTIFY countChanged)
    /// The most effects a chain holds (core::kMaxEffects).
    Q_PROPERTY(int most READ most CONSTANT)
    /// The effect the menus' commands act on: the card chosen last; -1 for
    /// none. It stays on its effect, by its identifier, when others move or
    /// go, through undo and redo too (ADR-0415).
    Q_PROPERTY(int current READ current WRITE setCurrent NOTIFY currentChanged)
    /// The current effect's identifier in its chain (ADR-0415); 0 for none.
    Q_PROPERTY(int currentId READ currentId NOTIFY currentChanged)
    /// Whether the current effect is bypassed.
    Q_PROPERTY(bool currentBypassed READ currentBypassed NOTIFY currentChanged)
    /// The current effect's kind as the window writes it; empty for none.
    Q_PROPERTY(QString currentName READ currentName NOTIFY currentChanged)
    /// The kinds an effect can be, as the Add menu lists them: each a map of
    /// `kind` (its name in the native format) and `name` (as the window
    /// writes it).
    Q_PROPERTY(QVariantList kinds READ kinds CONSTANT)

public:
    enum Role : int {
        KindRole = Qt::UserRole + 1, ///< the kind's name in the native format
        NameRole,                    ///< the kind as the window writes it
        BypassedRole,                ///< heard as if it were not there
        MovesRole,                   ///< some of its parameters change during the song
        AudibleRole,                 ///< it changes the sound (core::changesSound())
        EffectIdRole,                ///< its identifier in the chain (ADR-0415)
    };

    explicit EffectChainEditor(QObject* parent = nullptr);

    [[nodiscard]] ScoreDocument* document() const noexcept { return document_; }
    void setDocument(ScoreDocument* document);
    [[nodiscard]] QString chain() const { return chain_; }
    void setChain(const QString& chain);
    [[nodiscard]] int track() const noexcept;
    [[nodiscard]] bool ready() const noexcept { return place_.has_value(); }
    [[nodiscard]] int count() const noexcept { return static_cast<int>(rows_.size()); }
    [[nodiscard]] bool full() const noexcept { return rows_.size() >= core::kMaxEffects; }
    [[nodiscard]] static int most() noexcept { return static_cast<int>(core::kMaxEffects); }
    [[nodiscard]] int current() const noexcept { return current_; }
    void setCurrent(int current);
    [[nodiscard]] int currentId() const noexcept { return static_cast<int>(currentId_); }
    [[nodiscard]] bool currentBypassed() const noexcept;
    [[nodiscard]] QString currentName() const;
    [[nodiscard]] static QVariantList kinds();

    /// Puts an effect of `kind` (its name in the native format), every
    /// parameter at its default, before effect `at`, or at the end for -1:
    /// "Add effect". It becomes the current one. Returns whether it was added.
    Q_INVOKABLE bool add(const QString& kind, int at = -1);
    /// Takes effect `index` out: "Remove effect". The current effect stays
    /// current; when it was the one taken out, the one after it is.
    Q_INVOKABLE void remove(int index);
    /// Moves effect `from` to be effect `to`, the others keeping their order:
    /// "Move effect". The current effect stays current wherever it goes.
    Q_INVOKABLE void move(int from, int to);
    /// Bypasses effect `index`, or turns it on again: "Bypass effect", "Turn
    /// effect on".
    Q_INVOKABLE void setBypassed(int index, bool bypassed);
    /// Sets parameter `parameter` (its name in the native format) of effect
    /// `index` to `value`: "Change effect". What a knob does once its gesture
    /// ends.
    Q_INVOKABLE void setValue(int index, const QString& parameter, double value);

    // ---- QAbstractListModel ---------------------------------------------------
    [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

signals:
    void documentChanged();
    void chainChanged();
    void placeChanged();
    void countChanged();
    void currentChanged();

private:
    // What a card shows of an effect.
    struct Row {
        core::EffectId id = 0;
        core::EffectKind kind = core::EffectKind::Utility;
        bool bypassed = false;
        bool moves = false;
        bool audible = false;

        friend bool operator==(const Row&, const Row&) = default;
    };

    /// Reads the chain again and tells the views what changed, row by row,
    /// an effect moved as a row moved.
    void sync();
    /// Tells the views of `rows`, the chain's effects in the same number as
    /// now: a row moved when one effect alone moved, then the rows that
    /// differ; the whole list again when more changed.
    void syncSameCount(std::vector<Row> rows);
    /// What the current card shows; none without a current effect.
    [[nodiscard]] std::optional<Row> currentRow() const;
    /// The chain the editor shows, in the song being edited: none without one.
    [[nodiscard]] std::optional<core::ChainPlace> placeNow() const;
    /// The chain shown, as the song now holds it.
    [[nodiscard]] const std::vector<core::Effect>* effects() const;
    /// Runs `make`, a core edit of the chain shown, as one undo step; an edit
    /// the song refuses is told through the document. Returns whether the
    /// song changed.
    template <typename Make>
    bool edit(Make make);

    QPointer<ScoreDocument> document_;
    QString chain_ = QStringLiteral("track");
    std::optional<core::ChainPlace> place_;
    std::vector<Row> rows_;
    int current_ = -1;
    core::EffectId currentId_ = 0;
};

} // namespace ghostnote::app
