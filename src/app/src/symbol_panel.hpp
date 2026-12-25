// SPDX-License-Identifier: AGPL-3.0-or-later
// The side panel of symbols, as its views read it (ADR-0477).
#pragma once

#include <ghostnote/core/edit_places.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/signature.hpp>

#include "audio_controller.hpp"
#include "caret_editor.hpp"
#include "score_document.hpp"
#include "symbol_catalogue.hpp"
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

namespace ghostnote::app {

/// One symbol of the panel and how the caret's note has it. One object for
/// each, made once: moving the caret tells only those that change.
class PanelSymbolState : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Made by SymbolPanel")
    Q_PROPERTY(QString id READ id CONSTANT)
    /// Whether it opens something or changes the song's measures instead of
    /// being put on the note.
    Q_PROPERTY(bool action READ isAction CONSTANT)
    /// How far it can go, in cents; empty for what goes nowhere.
    Q_PROPERTY(QVariantList amounts READ amounts CONSTANT)
    /// Whether it spreads a chord over its strings in either order: its forms
    /// are shown with those of the other that does, and when its strings sound
    /// can be drawn (spread()).
    Q_PROPERTY(bool spreads READ spreads CONSTANT)
    /// Whether its curve can be drawn by hand.
    Q_PROPERTY(bool curve READ hasCurve CONSTANT)
    /// The effect whose key puts it on, as CaretEditor counts them, or -1.
    Q_PROPERTY(int effect READ effect CONSTANT)
    /// The window's command that does the same, as KeyMap names it, or "".
    Q_PROPERTY(QString command READ command CONSTANT)
    /// The form its key puts on.
    Q_PROPERTY(QString usualForm READ usualForm NOTIFY described)
    /// As the player of the track calls it.
    Q_PROPERTY(QString name READ name NOTIFY described)
    /// Its forms: `id`, `name`, `does` and `sign` (symbol_table.hpp).
    Q_PROPERTY(QVariantList forms READ forms NOTIFY described)

    /// The form the note has, or every note chosen; "" for none.
    Q_PROPERTY(QString form READ form NOTIFY changed)
    /// How far it goes there, in cents; how far it would go when it is not.
    Q_PROPERTY(int amount READ amount NOTIFY changed)
    /// The form shown: the note's or, without one, the usual form or the first
    /// that can go there.
    Q_PROPERTY(QString shown READ shown NOTIFY changed)
    /// Why none of its forms can go there, "" when one can.
    Q_PROPERTY(QString refusal READ refusal NOTIFY changed)
    /// What it is on the note, "Wide vibrato", or its name.
    Q_PROPERTY(QString label READ label NOTIFY changed)
    /// label, and how far it goes when it goes somewhere: "Bend 1½".
    Q_PROPERTY(QString title READ title NOTIFY changed)
    /// Whether it is on the note in its usual form, the one its key puts on.
    Q_PROPERTY(bool usual READ isUsual NOTIFY changed)
    /// Whether its drawing can be made to measure: how far it goes, its curve,
    /// when its strings sound.
    Q_PROPERTY(bool adjustable READ isAdjustable CONSTANT)

public:
    PanelSymbolState(Symbol symbol, QObject* parent);

    [[nodiscard]] QString id() const;
    [[nodiscard]] bool isAction() const;
    [[nodiscard]] QVariantList amounts() const;
    [[nodiscard]] bool spreads() const;
    [[nodiscard]] bool hasCurve() const;
    [[nodiscard]] int effect() const;
    [[nodiscard]] QString command() const { return QString::fromLatin1(entry_.command); }
    [[nodiscard]] QString usualForm() const;
    [[nodiscard]] QString name() const { return symbolText(entry_.name); }
    [[nodiscard]] QVariantList forms() const { return forms_; }
    [[nodiscard]] QString form() const { return state_.form; }
    [[nodiscard]] int amount() const { return state_.amount; }
    [[nodiscard]] QString shown() const { return state_.shown; }
    [[nodiscard]] QString refusal() const { return state_.refusal; }
    [[nodiscard]] QString label() const;
    [[nodiscard]] QString title() const;
    [[nodiscard]] bool isUsual() const;
    [[nodiscard]] bool isAdjustable() const { return entry_.amount > 0 || spreads(); }

    /// The text of the form `form`, "" when it has none of that name.
    Q_INVOKABLE [[nodiscard]] QString formName(const QString& form) const;
    Q_INVOKABLE [[nodiscard]] QString formDoes(const QString& form) const;
    Q_INVOKABLE [[nodiscard]] QString formSign(const QString& form) const;
    /// `cents` in steps as the score prints it, "1½", and "−1" down.
    Q_INVOKABLE [[nodiscard]] QString amountText(int cents) const;

    /// Whether `form` goes some way that `amount` says, not a curve drawn by
    /// hand nor a vibrato.
    Q_INVOKABLE [[nodiscard]] bool goesFar(const QString& form) const;
    [[nodiscard]] Symbol symbol() const { return entry_.symbol; }
    [[nodiscard]] SymbolPlayer player() const { return player_; }
    [[nodiscard]] const SymbolEntry& entry() const { return entry_; }
    /// Calls it as `player` does.
    void describe(SymbolPlayer player);
    /// Shows `mark`, what the notes it is about have of it, or that there are
    /// none for nullopt. `amount` is how far it would go, and `refused` why a
    /// form of it cannot go where an edit would, "" when it can.
    void read(const std::optional<CaretSymbols::Mark>& mark, int amount,
              const std::function<QString(std::string_view)>& refused);

signals:
    void described();
    void changed();

private:
    struct State {
        QString form{};
        int amount = 0;
        QString shown{};
        QString refusal{};
        friend bool operator==(const State&, const State&) = default;
    };
    [[nodiscard]] const SymbolForm* formAt(const QString& form) const;

    SymbolEntry entry_;
    SymbolPlayer player_ = SymbolPlayer::Guitar;
    QVariantList forms_;
    State state_;
};

/// The panel: the symbols of whoever plays the caret's track, in groups and in
/// rows, what the note has, the ones pinned and used lately, looking for one,
/// and putting them on and taking them off through the document.
class SymbolPanel : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ghostnote::app::ScoreDocument* document READ document WRITE setDocument NOTIFY
                   documentChanged)
    Q_PROPERTY(
        ghostnote::app::CaretEditor* editor READ editor WRITE setEditor NOTIFY documentChanged)
    /// What plays the symbols; null for none.
    Q_PROPERTY(AudioController* sound READ sound WRITE setSound NOTIFY soundChanged)
    /// Whether it follows the caret: not while it is hidden.
    Q_PROPERTY(bool following READ isFollowing WRITE setFollowing NOTIFY followingChanged)
    /// Whether what the player chose is kept from one run to the next.
    Q_PROPERTY(bool remember READ isRemembering WRITE setRemember NOTIFY rememberChanged)

    /// Who plays, one of `players`.
    Q_PROPERTY(QString player READ player NOTIFY playerChanged)
    /// "guitar", "bass", "keys", "bowed", "wind", "voice", "drums".
    Q_PROPERTY(QStringList players READ players CONSTANT)
    /// The groups: `id`, `shortName`, `name` and `symbols`, a list of
    /// PanelSymbolState.
    Q_PROPERTY(QVariantList groups READ groups NOTIFY playerChanged)
    /// Every sign at once: rows with `opens`, whether a group starts with it,
    /// and `blocks`, each with `apart`, whether another group starts there, and
    /// `cells`. A cell has a `kind`: "form" (`symbol`, `form`, `sign`), "amount"
    /// (`symbol`, `amount`), "more" (`symbol`), which opens its forms, or
    /// "semitone" (`step`).
    Q_PROPERTY(QVariantList rows READ rows NOTIFY playerChanged)

    /// Whether the caret is somewhere.
    Q_PROPERTY(bool hasCaret READ hasCaret NOTIFY changed)
    /// The note at the caret, "A3" or "Snare"; "" without one.
    Q_PROPERTY(QString note READ note NOTIFY changed)
    /// Where it is on strings: the string and the fret; "" elsewhere.
    Q_PROPERTY(QString place READ place NOTIFY changed)
    /// Its fret, or -1 for none, and how long it lasts, in quarter notes and in
    /// seconds; 0 without a note.
    Q_PROPERTY(int fret READ fret NOTIFY changed)
    Q_PROPERTY(double quarters READ quarters NOTIFY changed)
    Q_PROPERTY(double seconds READ seconds NOTIFY changed)
    /// Whether the note can go a semitone up or down.
    Q_PROPERTY(bool canRaise READ canRaise NOTIFY changed)
    Q_PROPERTY(bool canLower READ canLower NOTIFY changed)
    /// Counts every time the song is read again: what is asked for by a call,
    /// such as curve(), is asked for again when it goes up.
    Q_PROPERTY(int revision READ revision NOTIFY refreshed)
    /// The symbols the note, its beat and its measure have.
    Q_PROPERTY(QVariantList present READ present NOTIFY changed)
    /// The ids of the groups with one of them.
    Q_PROPERTY(QStringList presentGroups READ presentGroups NOTIFY changed)

    /// Pinned by the player, by id, and what they and those used lately are
    /// for this player, the pinned first.
    Q_PROPERTY(QStringList pinned READ pinned NOTIFY quickChanged)
    Q_PROPERTY(QVariantList quick READ quick NOTIFY quickChanged)
    /// How the panel shows its symbols: "cards", "list" or "all".
    Q_PROPERTY(QString view READ view WRITE setView NOTIFY viewChanged)

public:
    explicit SymbolPanel(QObject* parent = nullptr);

    [[nodiscard]] ScoreDocument* document() const { return document_; }
    void setDocument(ScoreDocument* document);
    [[nodiscard]] CaretEditor* editor() const { return editor_; }
    void setEditor(CaretEditor* editor);
    [[nodiscard]] AudioController* sound() const { return sound_; }
    void setSound(AudioController* sound);
    [[nodiscard]] bool isFollowing() const { return following_; }
    void setFollowing(bool following);
    [[nodiscard]] bool isRemembering() const { return remember_; }
    void setRemember(bool remember);

    [[nodiscard]] QString player() const;
    [[nodiscard]] static QStringList players();
    [[nodiscard]] QVariantList groups() const { return groups_; }
    [[nodiscard]] QVariantList rows() const { return rows_; }
    [[nodiscard]] bool hasCaret() const { return at_.caret; }
    [[nodiscard]] QString note() const { return at_.note; }
    [[nodiscard]] QString place() const { return at_.place; }
    [[nodiscard]] int fret() const { return at_.fret; }
    [[nodiscard]] double quarters() const { return at_.quarters; }
    [[nodiscard]] double seconds() const { return at_.seconds; }
    [[nodiscard]] bool canRaise() const { return at_.canRaise; }
    [[nodiscard]] bool canLower() const { return at_.canLower; }
    [[nodiscard]] int revision() const { return revision_; }
    [[nodiscard]] QVariantList present() const { return at_.present; }
    [[nodiscard]] QStringList presentGroups() const { return at_.groups; }
    [[nodiscard]] QStringList pinned() const { return pinned_; }
    [[nodiscard]] QVariantList quick() const;
    [[nodiscard]] QString view() const { return view_; }
    void setView(const QString& view);

    /// The symbol `id`, null for none of that name.
    Q_INVOKABLE [[nodiscard]] ghostnote::app::PanelSymbolState* symbol(const QString& id) const;
    /// Whether whoever plays the track has `id`, in a group or by looking for it.
    Q_INVOKABLE [[nodiscard]] bool offers(const QString& id) const;
    /// Why `form` of `id` cannot go on the note, or on any of those chosen, ""
    /// when it can or is there.
    Q_INVOKABLE [[nodiscard]] QString refusal(const QString& id, const QString& form) const;
    /// The name of what `form` of `id` would take the place of, "" for nothing.
    Q_INVOKABLE [[nodiscard]] QString replaced(const QString& id, const QString& form) const;

    /// Puts `form` of `id` on the note, `amount` cents far (0: as far as the
    /// last), or takes it off when it is there already unless `keep`. With an
    /// `amount` and no `form`, the one there goes that far, or the usual. Refused
    /// with its reason, as the document refuses an edit. An action is asked for
    /// through requested(), or done. With several notes chosen it goes on each of
    /// them or of their beats (core::EffectScope), and off when all have it.
    Q_INVOKABLE void apply(const QString& id, const QString& form, int amount = 0,
                           bool keep = false);
    /// Takes `id` off the note, or the notes chosen.
    Q_INVOKABLE void remove(const QString& id);
    /// Moves the note `semitones` up or down.
    Q_INVOKABLE void shift(int semitones);

    /// What `text` looks for, the best first: maps with `symbol`, `form`,
    /// `amount`, `where`, the group it is in, and `by`, the other word it was
    /// found by.
    Q_INVOKABLE [[nodiscard]] QVariantList find(const QString& text) const;
    /// What `text` looks for and this player does not have: maps with `name`,
    /// `sign` and `says`, who has it.
    Q_INVOKABLE [[nodiscard]] QVariantList foreign(const QString& text) const;

    /// Every symbol as the command palette lists it (ADR-0135), the note read
    /// once: a map for each form, less those drawn by hand, and for each amount,
    /// with an `id`, its `name`, the `group` it is in, more `words` that find it,
    /// its `keys`, whether it is `on` every note chosen, the `refusal` that keeps
    /// it off the note, and the `symbol`, `form` and `amount` apply() takes. One
    /// this player does not have is there once, refused with who has it. What
    /// opens a dialog is left out: the menus have it.
    Q_INVOKABLE [[nodiscard]] QVariantList commands() const;

    Q_INVOKABLE void togglePinned(const QString& id);

    /// The curve of a bend or of the whammy bar on the note, or the one its
    /// card would put on: points {at, cents}, `at` in per cent of the note and
    /// `cents` up from 0, down for the bar.
    Q_INVOKABLE [[nodiscard]] QVariantList curve(const QString& id) const;
    /// Puts a curve drawn by hand on, as one undo step.
    Q_INVOKABLE void setCurve(const QString& id, const QVariantList& points);
    /// When the notes of the caret's chord sound, as it is spread or as `id`
    /// would do it: `on`, whether it is; `lowFirst`, whether from the low notes
    /// up; `ticks` from the first note to the last, 480 a quarter, `most` those
    /// there is room for and `before` the per cent of them before the beat; and
    /// `notes`, what is written on each string, the high ones first. Empty
    /// without a chord.
    Q_INVOKABLE [[nodiscard]] QVariantMap spread(const QString& id) const;
    /// Spreads the chord over `ticks`, `before` per cent of them before the
    /// beat, as it is or as `id` does, as one undo step.
    Q_INVOKABLE void setSpread(const QString& id, int ticks, int before);
    /// Shows `form` of `id`, `amount` cents far, on the score where a click would
    /// put it (ScoreDocument::tryOut()), until endTryOut(), an edit or a move of
    /// the caret. Nothing for what cannot go there, is there already or opens
    /// something, nor for the breaks, which draw nothing of their own.
    Q_INVOKABLE void tryOut(const QString& id, const QString& form, int amount = 0);
    Q_INVOKABLE void endTryOut();
    /// Whether `id` can be heard: not without `sound`, nor what has no notes.
    Q_INVOKABLE [[nodiscard]] bool canHear(const QString& id) const;
    /// Plays `form` of `id`, `amount` cents far, on notes of its own; the
    /// caret's own beat when it has that curve or is spread that way, with a
    /// click on the beat for the second. Nothing while the song plays.
    Q_INVOKABLE void hear(const QString& id, const QString& form, int amount = 0);
    /// What sounds `semitones` from the note, "G♯4"; empty past either end.
    Q_INVOKABLE [[nodiscard]] QString pitchAt(int semitones) const;

signals:
    void documentChanged();
    void soundChanged();
    void followingChanged();
    void rememberChanged();
    void playerChanged();
    void changed();
    void refreshed();
    void quickChanged();
    void viewChanged();
    /// A dialog the window opens: "measure", "text", "lyrics", "chord" or
    /// "section".
    void requested(const QString& what);
    /// What was done, to be read aloud.
    void said(const QString& text);

private:
    struct At {
        bool caret = false;
        QString note{};
        QString place{};
        std::optional<core::Pitch> pitch{};
        core::KeySignature key{};
        int fret = -1;
        double quarters = 0.0;
        double seconds = 0.0;
        bool canRaise = false;
        bool canLower = false;
        QVariantList present{};
        QStringList groups{};
        friend bool operator==(const At&, const At&) = default;
    };
    static constexpr std::size_t kMostRecent = 6;

    /// What the places of the notes chosen have, by core::EffectScope, each
    /// read when first asked for.
    using ChosenSymbols = std::array<std::optional<std::vector<CaretSymbols>>, 4>;
    /// The song when the caret has a place in it, else null.
    [[nodiscard]] const core::Song* song() const;
    /// Where the panel is: the caret, or with notes chosen elsewhere the first
    /// of them, since those are what an edit changes; with measures selected, the
    /// first note of the caret's.
    [[nodiscard]] core::Caret notePlace() const;
    [[nodiscard]] std::optional<CaretSymbols> caretSymbols() const;
    /// Where `form` of `symbol` goes (ScoreDocument::places()): notes or beats, the caret,
    /// or the measure of notePlace().
    [[nodiscard]] std::vector<core::Caret> places(Symbol symbol, std::string_view form) const;
    [[nodiscard]] PanelSymbolState& state(Symbol symbol) const {
        return *states_[static_cast<std::size_t>(symbol)];
    }
    /// What every place an edit of `symbol` goes to has of it, from what
    /// notePlace() has: nothing when they differ, no amount when only that does.
    [[nodiscard]] CaretSymbols::Mark sharedMark(Symbol symbol, const CaretSymbols& here) const;
    /// Why `form` of `symbol` can go on none of the places an edit of it goes
    /// to, "" when it can on one; `here` reads notePlace(). The others are only
    /// looked at when that one cannot have it, and only a few of them; `read`
    /// keeps them for the next form asked about while nothing changes.
    [[nodiscard]] QString refusalFor(Symbol symbol, std::string_view form, const CaretSymbols& here,
                                     ChosenSymbols& read) const;
    [[nodiscard]] int amountFor(Symbol symbol) const;
    void refresh();
    void describePlayer(SymbolPlayer player);
    void readPlace(const CaretSymbols& caret, At& at) const;
    void act(Symbol symbol);
    /// What puts `form` of `id` on the note, null when nothing of it would show.
    [[nodiscard]] std::unique_ptr<core::Command> tried(const QString& id, const QString& form,
                                                       int amount) const;
    /// core::togglePlaces() at places(), leaving out those the catalogue
    /// refuses; says why when nothing changes. Whether it put the symbol on,
    /// nothing for no change.
    std::optional<bool> change(Symbol symbol, std::string_view form, const core::PlaceTest& has,
                               const core::PlaceEdit& put, const core::PlaceEdit& take);
    void used(Symbol symbol);
    void save(const QString& key, const QVariant& value) const;

    QPointer<ScoreDocument> document_;
    QPointer<CaretEditor> editor_;
    QPointer<AudioController> sound_;
    std::array<PanelSymbolState*, kSymbolCount> states_{};
    std::optional<SymbolPlayer> player_;
    QVariantList groups_;
    QVariantList rows_;
    At at_;
    QStringList pinned_;
    /// Used lately by each player, the last first; until something is, what
    /// the catalogue proposes.
    std::array<std::vector<Symbol>, kSymbolPlayerCount> recent_;
    std::array<int, kSymbolCount> amounts_{}; ///< how far each went last, 0 for never
    QString view_ = QStringLiteral("cards");
    mutable std::unique_ptr<SymbolSearch> search_; ///< made when something is looked for
    int revision_ = 0;
    bool following_ = true;
    bool remember_ = false;
};

} // namespace ghostnote::app
