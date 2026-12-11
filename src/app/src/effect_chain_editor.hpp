// SPDX-License-Identifier: AGPL-3.0-or-later
// A chain of mixing effects (ADR-0340) as the lower panel shows and edits it
// (ADR-0413): the caret's track's, the reverb bus's, the delay bus's or the
// master's, one row an effect, in the order the sound goes through them.
#pragma once

#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/effect_macros.hpp>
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

#include <array>
#include <cstdint>
#include <functional>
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

    // ---- The full view (ADR-0413) ------------------------------------------
    /// The effect whose full view is open, by its identifier in the chain
    /// shown (ADR-0415); 0 for none. It stays on its effect when others are
    /// added, removed or moved and through undo and redo, and closes when its
    /// effect is taken out. Another chain shown keeps it: the view shows
    /// while the chain holds an effect of that identifier.
    Q_PROPERTY(int openId READ openId WRITE setOpenId NOTIFY openChanged)
    /// The open effect's place in the chain; -1 while none shows.
    Q_PROPERTY(int open READ open NOTIFY openChanged)
    /// The open effect's kind in the native format, and as the window writes it.
    Q_PROPERTY(QString openKind READ openKind NOTIFY openChanged)
    Q_PROPERTY(QString openName READ openName NOTIFY openChanged)
    /// Its parameters in the sections its view shows (effectSections()): each
    /// a map of `title`, `expert`, `group` and `parameters`, each of those a
    /// map of `place`, `name` (as the window writes it), `unit` (the native
    /// format's), `min`, `max`, `initial`, `choices` (as the window writes
    /// them) and `steps` (the values a switch or a choice has; 0 for others).
    Q_PROPERTY(QVariantList openSections READ openSections NOTIFY openChanged)
    /// Its values in the order of its kind's parameters, as the song holds
    /// them.
    Q_PROPERTY(QVariantList openValues READ openValues NOTIFY openValuesChanged)
    Q_PROPERTY(bool openBypassed READ openBypassed NOTIFY openValuesChanged)
    /// Its macros as a card's knobs read them (macrosOf()).
    Q_PROPERTY(QVariantList openMacros READ openMacros NOTIFY openValuesChanged)
    /// Whether every one of its values is its default (core::effectAtDefaults()).
    Q_PROPERTY(bool openAtDefaults READ openAtDefaults NOTIFY openValuesChanged)
    /// The view kept from one run to the next: "<chain>:<identifier>" of the
    /// open effect ("track:3"), or empty for none. Setting it shows that
    /// chain and opens that effect.
    Q_PROPERTY(QString view READ view WRITE setView NOTIFY viewChanged)
    /// The places (in the open effect's kind's parameters) of the parameters
    /// the macro under the pointer moves, to light in the full view; empty
    /// when none is (lightMacro()).
    Q_PROPERTY(QVariantList lit READ lit NOTIFY litChanged)

public:
    enum Role : int {
        KindRole = Qt::UserRole + 1, ///< the kind's name in the native format
        NameRole,                    ///< the kind as the window writes it
        BypassedRole,                ///< heard as if it were not there
        MovesRole,                   ///< some of its parameters change during the song
        AudibleRole,                 ///< it changes the sound (core::changesSound())
        EffectIdRole,                ///< its identifier in the chain (ADR-0415)
        MacroCountRole,              ///< how many macros its card shows (ADR-0417)
        MacrosRole,                  ///< those macros, see macrosOf()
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

    [[nodiscard]] int openId() const noexcept { return static_cast<int>(openId_); }
    void setOpenId(int id);
    [[nodiscard]] int open() const noexcept;
    [[nodiscard]] QString openKind() const;
    [[nodiscard]] QString openName() const;
    [[nodiscard]] QVariantList openSections() const { return openSections_; }
    [[nodiscard]] QVariantList openValues() const { return openValues_; }
    [[nodiscard]] bool openBypassed() const;
    [[nodiscard]] QVariantList openMacros() const;
    [[nodiscard]] bool openAtDefaults() const;
    [[nodiscard]] QString view() const;
    void setView(const QString& view);

    /// `value` of the open effect's parameter `parameter` (its place) as the
    /// window writes it (formatEffectValue()); empty for none.
    Q_INVOKABLE [[nodiscard]] QString formatValue(int parameter, double value) const;
    /// The value of the open effect's parameter `parameter` that `text`
    /// writes, typed into its knob (parseEffectValue()), a time as a note
    /// value at the tempo at the caret; NaN for text that writes none.
    Q_INVOKABLE [[nodiscard]] double parseValue(int parameter, const QString& text) const;
    /// Where `value` of the open effect's parameter stands along its knob's
    /// travel, from 0 to 1 (effectShare()), and the value at `share` of it.
    Q_INVOKABLE [[nodiscard]] double share(int parameter, double value) const;
    Q_INVOKABLE [[nodiscard]] double valueAt(int parameter, double share) const;
    /// A knob being dragged: playback hears `value` of the open effect's
    /// parameter `parameter` at once, without an undo step and without
    /// touching the song (ScoreDocument::previewEffect(), ADR-0413). Returns
    /// whether it was handed over.
    Q_INVOKABLE bool preview(int parameter, double value);
    /// The drag given up: playback hears the song's value again.
    Q_INVOKABLE void endPreview(int parameter);
    /// The knob let go, or a value typed: the open effect's parameter
    /// `parameter` is `value` (clamped into its range), one "Change effect".
    Q_INVOKABLE void commit(int parameter, double value);
    // ---- Macros (ADR-0413, ADR-0417) ---------------------------------------
    // A card's macros, addressed by the effect's identifier and the macro's
    // place in core::effectMacros(): any effect of the chain, open or not.
    // A macro keeps no value: its position is read from the song.

    /// The macro as a knob shows it, written with the lead parameter's
    /// value at `position`, 0 to 1; empty for none.
    Q_INVOKABLE [[nodiscard]] QString macroText(int effectId, int macro, double position) const;
    /// A macro knob being dragged: playback hears each parameter it moves at
    /// once, each a store without an undo step and without touching the song
    /// (ScoreDocument::previewEffect()). Returns whether it was handed over.
    Q_INVOKABLE bool previewMacro(int effectId, int macro, double position);
    /// The drag given up: playback hears the song's values again.
    Q_INVOKABLE void endMacroPreview(int effectId, int macro);
    /// The knob let go: the macro is at `position`, every parameter it moves
    /// set as one "Change effect".
    Q_INVOKABLE void commitMacro(int effectId, int macro, double position);
    /// The pointer is over macro `macro` of effect `effectId`, or left it
    /// (-1): `lit` names what it moves in the open view, when the effect is
    /// the open one.
    Q_INVOKABLE void lightMacro(int effectId, int macro);
    [[nodiscard]] QVariantList lit() const;

    /// Turns the open effect off or on: one undo step.
    Q_INVOKABLE void setOpenBypassed(bool bypassed);
    /// Puts every value of the open effect back to its default: one "Reset
    /// effect".
    Q_INVOKABLE void resetOpen();
    /// Whether the values of section `section` of openSections are their
    /// defaults, and puts them back to them: one "Reset effect".
    Q_INVOKABLE [[nodiscard]] bool sectionAtDefaults(int section) const;
    Q_INVOKABLE void resetSection(int section);

    // ---- For a kind's own display (C++, ADR-0424) ----------------------------
    /// The open effect as the song holds it now; none while none shows.
    [[nodiscard]] const core::Effect* openEffectNow() const { return openEffect(); }
    /// A core edit of the open effect: given the song, its chain's place and
    /// the effect's index there, the command.
    using OpenEdit = std::function<std::unique_ptr<core::Command>(const core::Song&,
                                                                  core::ChainPlace, std::size_t)>;
    /// Runs `make` on the open effect as one undo step; an edit the song
    /// refuses is told through the document. Returns whether the song
    /// changed.
    bool editOpen(const OpenEdit& make);
    /// Part `part` of the open effect heard alone (an equaliser's band), or
    /// none, through the player only (ScoreDocument::soloEffect()).
    void soloOpen(std::optional<std::size_t> part);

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
    void openChanged();
    void openValuesChanged();
    void viewChanged();
    void litChanged();

private:
    // What a card shows of an effect.
    struct Row {
        core::EffectId id = 0;
        core::EffectKind kind = core::EffectKind::Utility;
        bool bypassed = false;
        bool moves = false;
        bool audible = false;
        // The macros its card shows: their places in the kind's table and
        // where each stands (core::faceMacros()).
        std::uint8_t macroCount = 0;
        std::array<std::uint8_t, core::kMostMacros> macros{};
        std::array<float, core::kMostMacros> positions{};

        friend bool operator==(const Row&, const Row&) = default;
    };

    /// The macros of row `row` as the card's knobs read them: a list of
    /// maps of `name`, `place` (-1: not a parameter), `macroPlace`,
    /// `effectId`, `position`, `initial`, `origin` (where its arc starts),
    /// `text` (the lead's value), and the `min`, `max`, `steps`, `unit` and
    /// `choices` of a knob.
    [[nodiscard]] QVariantList macrosOf(const Row& row) const;
    /// The effect of identifier `effectId` in the chain shown, and its row.
    [[nodiscard]] const core::Effect* effectOf(int effectId) const;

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
    /// The open effect as the song holds it now; none while none shows.
    [[nodiscard]] const core::Effect* openEffect() const;
    /// The open effect's parameter at `parameter`; none for one it lacks.
    [[nodiscard]] const core::EffectParameter* openParameter(int parameter) const;
    /// Reads the open effect again: its kind (its sections) and its values.
    void syncOpen(bool chainShown);
    /// The places of section `section` of the open effect's view.
    [[nodiscard]] std::vector<std::size_t> sectionPlaces(int section) const;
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
    // The full view: the effect open, by its identifier, the kind its
    // sections were made for, and what the view reads.
    core::EffectId openId_ = 0;
    QVariantList lit_;
    std::optional<core::EffectKind> openKind_;
    QVariantList openSections_;
    QVariantList openValues_;
    bool openBypassed_ = false;
};

} // namespace ghostnote::app
