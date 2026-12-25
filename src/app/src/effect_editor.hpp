// SPDX-License-Identifier: AGPL-3.0-or-later
// What the frame of the effects reads and writes, whatever holds the effects
// (ADR-0413, ADR-0441): the base of the editor of a chain of effects and of a
// rig's blocks.
#pragma once

#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/effect_macros.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/parameter_text.hpp>

#include "effect_preset_store.hpp"
#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QModelIndex>
#include <QString>
#include <QVariant>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::app {

class ScoreDocument;
class SongMemory;
struct EffectSetting;
struct KeptEffect;

/// A list of effects that the frame of the Effects tab shows and edits: a card
/// an effect, the full view of one of them (its sections, values, macros and
/// switch), and what a knob does (a value previewed while it turns, written
/// once it is let go, a macro, a part heard alone, a reset).
///
/// It knows nothing of where the effects sit. The editor of a chain
/// (EffectChainEditor) and, later, of a rig's blocks derive from it and answer
/// four things: the effect of an identifier as the song holds it now, how to
/// write one of its values, its switch, its macros and its defaults as one
/// undo step, and how to hand a value to playback while it is dragged. The
/// rows change one by one, so that a card stays while another is edited.
///
/// The effects' identifiers are the ones of ADR-0415: they name an effect
/// within its list and stay with it when others move, through undo and redo.
class EffectEditor : public QAbstractListModel {
    Q_OBJECT
    QML_NAMED_ELEMENT(EffectEditor)
    QML_UNCREATABLE("An EffectEditor is the base of the editors of effects")
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    /// The effect the menus' commands act on: the card chosen last; -1 for
    /// none. It stays on its effect, by its identifier, when others move or
    /// go, through undo and redo too (ADR-0415).
    Q_PROPERTY(int current READ current WRITE setCurrent NOTIFY currentChanged)
    /// The current effect's identifier; 0 for none.
    Q_PROPERTY(int currentId READ currentId NOTIFY currentChanged)
    /// Whether the current effect is bypassed.
    Q_PROPERTY(bool currentBypassed READ currentBypassed NOTIFY currentChanged)
    /// The current effect's kind as the window writes it; empty for none.
    Q_PROPERTY(QString currentName READ currentName NOTIFY currentChanged)

    // ---- The full view (ADR-0413) ------------------------------------------
    /// The effect whose full view is open, by its identifier (ADR-0415); 0
    /// for none. It stays on its effect when others are added, removed or
    /// moved and through undo and redo, and closes when its effect is taken
    /// out.
    Q_PROPERTY(int openId READ openId WRITE setOpenId NOTIFY openChanged)
    /// The open effect's place in the list; -1 while none shows.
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
    /// Its controls in pages of two rows (ADR-0484): `title` (empty for the
    /// first), `group` (an equaliser's band, else -1) and how many `rows`.
    Q_PROPERTY(QVariantList openPages READ openPages NOTIFY openChanged)
    /// Its values in the order of its kind's parameters, as the song holds
    /// them.
    Q_PROPERTY(QVariantList openValues READ openValues NOTIFY openValuesChanged)
    Q_PROPERTY(bool openBypassed READ openBypassed NOTIFY openValuesChanged)
    /// Its macros as a card's knobs read them (macrosOf()).
    Q_PROPERTY(QVariantList openMacros READ openMacros NOTIFY openValuesChanged)
    /// Whether every one of its values is its default (core::effectAtDefaults()),
    /// the player's own for the kind when they made one.
    Q_PROPERTY(bool openAtDefaults READ openAtDefaults NOTIFY openValuesChanged)
    /// The places (in the open effect's kind's parameters) of the parameters
    /// the macro under the pointer moves, to light in the full view; empty
    /// when none is (lightMacro()).
    Q_PROPERTY(QVariantList lit READ lit NOTIFY litChanged)
    /// What moves each parameter of the open effect besides the hand, by the
    /// parameter's place: each a map of `macro` (the slot of the macro that
    /// drives it, from 1; 0 for none), `macroName`, `from` and `to` (its range,
    /// as shares of the knob's travel), `snapshot` (the snapshot shown holds its
    /// own value), `lane` (it changes during the song), `follows` ("notes",
    /// "wah" or empty), `whole` (a snapshot is shown and cannot hold it: what
    /// is turned is the whole rig's) and `text` (those, in words). A map with
    /// none of them is empty; a chain's effects have none (ADR-0441,
    /// section 2).
    Q_PROPERTY(QVariantList openMarks READ openMarks NOTIFY marksChanged)

    // ---- Presets and A/B in the header (ADR-0413, sections 6 and 7; ADR-0457) ----
    /// Whether the header offers presets and A/B for the effects of this
    /// editor (a chain's, a rig's blocks').
    Q_PROPERTY(bool presetsOffered READ presetsOffered CONSTANT)
    /// Whether the player may keep their own defaults for a kind of effect
    /// here (a rig's blocks): the presets popup then offers it.
    Q_PROPERTY(bool defaultsOffered READ defaultsOffered CONSTANT)
    /// Whether the player has an own default for the open effect's kind.
    Q_PROPERTY(bool openHasDefault READ openHasDefault NOTIFY presetChanged)
    /// The preset chosen last into the open effect, as the window writes its
    /// name; empty when none was since it opened.
    Q_PROPERTY(QString openPreset READ openPreset NOTIFY presetChanged)
    /// Whether that preset is one of the player's files, which Save writes
    /// over.
    Q_PROPERTY(bool openPresetMine READ openPresetMine NOTIFY presetChanged)
    /// Whether the open effect's values moved away from that preset's.
    Q_PROPERTY(bool openPresetEdited READ openPresetEdited NOTIFY presetChanged)
    /// Which of the two settings of A/B the open effect shows: "A" or "B".
    Q_PROPERTY(QString abSide READ abSide NOTIFY presetChanged)

public:
    enum Role : int {
        KindRole = Qt::UserRole + 1, ///< the kind's name in the native format
        NameRole,                    ///< the kind as the window writes it
        BypassedRole,                ///< heard as if it were not there
        MovesRole,                   ///< some of its parameters change during the song
        AudibleRole,                 ///< it changes the sound (core::changesSound())
        EffectIdRole,                ///< its identifier (ADR-0415)
        MacroCountRole,              ///< how many macros its card shows (ADR-0417)
        MacrosRole,                  ///< those macros, see macrosOf()
        RowRole,                     ///< its place in the editor's own list
    };

    explicit EffectEditor(QObject* parent = nullptr);

    [[nodiscard]] int count() const noexcept { return static_cast<int>(rows_.size()); }
    [[nodiscard]] int current() const noexcept { return current_; }
    void setCurrent(int current);
    [[nodiscard]] int currentId() const noexcept { return static_cast<int>(currentId_); }
    [[nodiscard]] bool currentBypassed() const noexcept;
    [[nodiscard]] QString currentName() const;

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
    [[nodiscard]] QVariantList openPages() const;
    /// The rows of page `page` of openPages, each a list of parameters as
    /// openSections gives them.
    Q_INVOKABLE [[nodiscard]] QVariantList pageRows(int page) const;
    /// Whether everything on page `page` is at its defaults.
    Q_INVOKABLE [[nodiscard]] bool pageAtDefaults(int page) const;
    [[nodiscard]] QVariantList openValues() const { return openValues_; }
    [[nodiscard]] bool openBypassed() const;
    [[nodiscard]] QVariantList openMacros() const;
    [[nodiscard]] bool openAtDefaults() const;

    /// `value` of the open effect's parameter `parameter` (its place) as the
    /// window writes it (formatEffectValue()); empty for none.
    Q_INVOKABLE [[nodiscard]] QString formatValue(int parameter, double value) const;
    /// The value of the open effect's parameter `parameter` that `text`
    /// writes, typed into its knob (parseEffectValue()), a time as a note
    /// value at the tempo of valueReading(); NaN for text that writes none.
    Q_INVOKABLE [[nodiscard]] double parseValue(int parameter, const QString& text) const;
    /// Where `value` of the open effect's parameter stands along its knob's
    /// travel, from 0 to 1 (effectShare()), and the value at `share` of it.
    Q_INVOKABLE [[nodiscard]] double share(int parameter, double value) const;
    Q_INVOKABLE [[nodiscard]] double valueAt(int parameter, double share) const;
    /// A knob being dragged: playback hears `value` of the open effect's
    /// parameter `parameter` at once, without an undo step and without
    /// touching the song (hearValue()). Returns whether it was handed over.
    Q_INVOKABLE bool preview(int parameter, double value);
    /// The drag given up: playback hears the song's value again (hearEnd()).
    Q_INVOKABLE void endPreview(int parameter);
    /// A drag of the open effect's parameter ended in an edit the caller made
    /// itself (editBand(), a gesture that wrote more than one value): what was
    /// handed to playback is over (hearEnd()).
    void gestureDone(int parameter);
    /// The knob let go, or a value typed: the open effect's parameter
    /// `parameter` is `value` (clamped into its range), one "Change effect".
    Q_INVOKABLE void commit(int parameter, double value);

    // ---- Macros (ADR-0413, ADR-0417) ---------------------------------------
    // A card's macros, addressed by the effect's identifier and the macro's
    // place in core::effectMacros(): any effect of the list, open or not. A
    // macro keeps no value: its position is read from the song.

    /// The macro as a knob shows it, written with the lead parameter's
    /// value at `position`, 0 to 1; empty for none.
    Q_INVOKABLE [[nodiscard]] QString macroText(int effectId, int macro, double position) const;
    /// A macro knob being dragged: playback hears each parameter it moves
    /// at once, each a store without an undo step and without touching the
    /// song (hearValue()). Returns whether it was handed over.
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
    [[nodiscard]] QVariantList openMarks() const { return openMarks_; }

    // ---- Knobs that are not an effect's own (ADR-0441) ----------------------------
    // A rig's macros and its trim are knobs of the strip's frame too, named by
    // the kind of knob ("macro", "trim") and its slot; a chain has none.

    /// The knob as it is written at `value`, empty for none.
    Q_INVOKABLE [[nodiscard]] virtual QString rigKnobText(const QString& knob, int which,
                                                          double value) const;
    /// The knob being dragged: playback hears `value`. Returns whether it was handed over.
    Q_INVOKABLE virtual bool previewRigKnob(const QString& knob, int which, double value);
    /// The drag given up: playback hears the song's value again.
    Q_INVOKABLE virtual void endRigKnob(const QString& knob, int which);
    /// The knob let go at `value`: one undo step, then what was heard is over.
    Q_INVOKABLE virtual void commitRigKnob(const QString& knob, int which, double value);
    /// What a snapshot's own value of a knob does (the open effect's parameter
    /// `which` for an empty `knob`): it goes, so the knob shows the rig's value
    /// again; or it becomes the rig's own.
    Q_INVOKABLE virtual void takeBack(const QString& knob, int which);
    Q_INVOKABLE virtual void giveToRig(const QString& knob, int which);
    /// The knob the player touched last, which the commands "Back to the rig's
    /// value" and "Give it to the whole rig" act on.
    Q_INVOKABLE virtual void touchKnob(const QString& knob, int which);

    // ---- Where the meters listen (ADR-0413, ADR-0448, ADR-0449) -----------------------
    // A full view reads the sound around the open effect and the gain it takes off
    // from the meters. Where those points are depends on what holds the effect:
    // a chain's effect has them in its chain, a rig's block in its rig.

    /// The meter point `side` ("before" or "after") the open effect, as the hub
    /// names it, given `chainPoint`, the point after the chain the view was
    /// handed ("track:2"); empty while none is open. A chain's is
    /// "<chain>:before:<id>"; a rig's editor answers with its own.
    Q_INVOKABLE [[nodiscard]] virtual QString meterPoint(const QString& chainPoint,
                                                         const QString& side) const;
    /// The point whose reading carries the gain the open effect takes off
    /// (MeterLevels::reductionOf()): the chain's own point; a rig block's, the
    /// rig's output.
    Q_INVOKABLE [[nodiscard]] virtual QString reductionPoint(const QString& chainPoint) const;

    /// Turns the open effect off or on: one undo step.
    Q_INVOKABLE void setOpenBypassed(bool bypassed);
    /// Puts every value of the open effect back to its default (the player's
    /// own for its kind when they made one, ADR-0457): one "Reset effect".
    Q_INVOKABLE void resetOpen();
    /// Whether the values of section `section` of openSections are their
    /// defaults (the player's own for the kind when they made one), and puts
    /// them back to them: one "Reset effect".
    Q_INVOKABLE [[nodiscard]] bool sectionAtDefaults(int section) const;
    Q_INVOKABLE void resetSection(int section);

    // ---- Presets and A/B (ADR-0413, sections 6 and 7; ADR-0457) ------------------
    [[nodiscard]] virtual bool presetsOffered() const { return false; }
    [[nodiscard]] virtual bool defaultsOffered() const { return false; }
    [[nodiscard]] bool openHasDefault() const;
    [[nodiscard]] QString openPreset() const;
    [[nodiscard]] bool openPresetMine() const;
    [[nodiscard]] bool openPresetEdited() const;
    [[nodiscard]] QString abSide() const;

    /// The presets of the open effect's kind that `search` finds: Ghostnote's,
    /// then the player's (EffectPresetStore). Each a map of `row` (what the
    /// calls below take), `title`, `tags` (as the window writes them),
    /// `mine` (one of the player's files), `usable` (it opens something) and
    /// `problem`. The list is kept until the next call, which the rows name.
    Q_INVOKABLE QVariantList presetList(const QString& search = {});
    /// Moving through the list: playback hears the open effect at preset
    /// `row`'s values at once, without an undo step, as a dragged knob is
    /// (ADR-0413, section 7). Returns whether it was handed over.
    Q_INVOKABLE bool previewPreset(int row);
    /// The list left without choosing: playback hears the song's values again.
    Q_INVOKABLE void endPresetPreview();
    /// Preset `row` opened into the open effect: every value it gives, one
    /// "Apply preset". Returns whether the song changed or stood so already.
    Q_INVOKABLE bool choosePreset(int row);
    /// Writes the open effect's every setting over the player's preset chosen
    /// last into it; false when there is none (the window asks for a name).
    Q_INVOKABLE bool savePreset();
    /// Whether the player has a preset of the open effect's kind called
    /// `name`: saving under it writes over that one, which the window asks
    /// about first.
    Q_INVOKABLE bool hasPreset(const QString& name);
    /// Writes the open effect's every setting as the player's preset called
    /// `name`, with `tags` separated by commas, over the one of that name when
    /// there is one. Returns whether it was written; why not goes to failed().
    Q_INVOKABLE bool savePresetAs(const QString& name, const QString& tags);
    /// Deletes the player's preset `row` of the last list.
    Q_INVOKABLE bool removePreset(int row);
    /// Makes the open effect's every setting the player's own default for its
    /// kind: the player's preset of the kind tagged "default", written over the
    /// one there is, else a new one. Returns whether it was written; why not
    /// goes to presetFailed().
    Q_INVOKABLE bool saveDefault();
    /// Gives up the player's own default for the open effect's kind (the
    /// file is deleted). Returns whether there was one.
    Q_INVOKABLE bool clearDefault();

    /// Switches the open effect between A and B: its values and the other
    /// setting swap, one "Change effect"; the first switch keeps the values
    /// as both. The other setting is kept for as long as the song is open
    /// (SongMemory), never in the song or its file, and which side shows goes
    /// with the values through undo and redo: undone past the switch, the
    /// side and the values are the ones from before it, and the other side
    /// holds what was switched to.
    Q_INVOKABLE void switchAB();
    /// Makes the other setting equal to the one shown ("Copy A to B").
    Q_INVOKABLE void copyAB();

    /// The store the presets come from; the window's (shared()) until set.
    void setPresetStore(EffectPresetStore* store) noexcept { store_ = store; }
    [[nodiscard]] EffectPresetStore& presetStore() const noexcept { return *store_; }

    // ---- For a kind's own display (C++, ADR-0424) ----------------------------
    /// The open effect as the song holds it now; none while none shows.
    [[nodiscard]] const core::Effect* openEffectNow() const { return openEffect(); }
    /// The seconds a whole note lasts where the song is (the tempo at the
    /// caret): what a time in note values is worked out at. A delay's or a
    /// reverb's view that is open hears of a change through openValuesChanged().
    [[nodiscard]] double secondsPerWhole() const { return valueReading().secondsPerWhole; }
    /// A core edit of the open effect of a chain: given the song, its chain's
    /// place and the effect's index there, the command.
    using OpenEdit = std::function<std::unique_ptr<core::Command>(const core::Song&,
                                                                  core::ChainPlace, std::size_t)>;
    /// Runs `make` on the open effect as one undo step; an edit the song
    /// refuses is told through the document. Returns whether the song
    /// changed. An editor whose effects sit outside a chain has no edit of
    /// that shape and changes nothing.
    virtual bool editOpen(const OpenEdit& make);
    /// Several values of the open effect set as one undo step, wherever it
    /// sits: a handle that moves two. Returns whether the song changed.
    bool changeOpen(std::span<const core::ParameterValue> values);
    /// What a display of an equaliser changes in a band (ADR-0424).
    struct BandEdit {
        enum class Kind : std::uint8_t { Add, Change, Remove };
        Kind kind = Kind::Change;
        std::size_t band = 0; ///< the band; unused for Add, which takes the first free one
        core::EqBand value{}; ///< the band's new values; unused for Remove
    };
    /// Runs `edit` on the open equaliser as one undo step ("Add band",
    /// "Change band", "Remove band"); an edit the song refuses is told through
    /// the document. Returns whether the song changed. A chain's is core's
    /// edit of its band (editOpen()); an editor whose effects sit elsewhere
    /// writes the band's values as it can.
    virtual bool editBand(const BandEdit& edit);
    /// Part `part` of the open effect heard alone (an equaliser's band), or
    /// none (hearPart()).
    void soloOpen(std::optional<std::size_t> part);

    // ---- QAbstractListModel ---------------------------------------------------
    [[nodiscard]] int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

signals:
    void countChanged();
    void currentChanged();
    void openChanged();
    void openValuesChanged();
    /// The open effect, or the list it is open in, changed: what a view kept
    /// from one run to the next holds.
    void viewChanged();
    void litChanged();
    /// The marks of the open effect's parameters changed.
    void marksChanged();
    /// The open effect's preset or A/B changed.
    void presetChanged();
    /// Saving or deleting a preset failed, with the reason to show.
    void presetFailed(const QString& message);
    /// An undo or a redo was asked for and is not applied yet
    /// (ScoreDocument::historyStepping()), or another effect, track, rig,
    /// snapshot or song is about to show: what a hand holds of the effects shown is
    /// let go, or kept, first.
    void historyStepping();

protected:
    /// Opens `wanted` for a chain that changed already, when nothing held can be
    /// written any more.
    void openAs(core::EffectId wanted);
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

    /// What the card of `effect` shows.
    [[nodiscard]] static Row rowOf(const core::Effect& effect);

    // ---- What a place of effects answers -----------------------------------------
    /// The effect of identifier `id` as the song holds it now; none for one
    /// the list lacks, or without a song.
    [[nodiscard]] virtual const core::Effect* effectWithId(core::EffectId id) const = 0;
    /// Effect `id`'s parameter `parameter` is `value`: one "Change effect",
    /// through the document, which an edit it refuses tells. Returns whether
    /// the song changed.
    virtual bool writeValue(core::EffectId id, std::size_t parameter, double value) = 0;
    /// Effect `id` bypassed, or turned on again: one undo step.
    virtual bool writeBypass(core::EffectId id, bool bypassed) = 0;
    /// Effect `id`'s parameters at `places` (every one when empty) back to
    /// their defaults: one "Reset effect". With `to` (its kind's every value,
    /// in order: the player's own default for the kind, ownStart()) back to
    /// those instead of the kind's own.
    virtual bool writeReset(core::EffectId id, std::span<const std::size_t> places,
                            std::span<const double> to) = 0;
    /// The player's own default for `kind`, every value in order, when this
    /// editor offers them (defaultsOffered()) and they made one; else empty.
    /// A new effect of the kind starts from it and a reset goes back to it.
    [[nodiscard]] std::vector<double> ownStart(core::EffectKind kind) const;
    /// Macro `macro` of effect `id` at `position`: every parameter it moves set
    /// as one "Change effect".
    virtual bool writeMacro(core::EffectId id, std::size_t macro, double position) = 0;
    /// Hands playback `value` of effect `id`'s parameter at once, without an
    /// undo step and without touching the song. Returns whether it did.
    virtual bool hearValue(core::EffectId id, std::size_t parameter, double value) = 0;
    /// Hands playback part `part` of effect `id` to hear alone, or none.
    virtual void hearPart(core::EffectId id, std::optional<std::size_t> part);
    /// The hearing of effect `id`'s parameter ends: `edited` when the edit
    /// that keeps what was heard has been made, else the drag was given up or
    /// nothing changed. By default playback hears the song's value again when
    /// nothing was edited (a preview is one store that the edited song
    /// replaces); an editor whose previews hold until they are let go lets this
    /// one go in both cases, after the edit.
    virtual void hearEnd(core::EffectId id, std::size_t parameter, bool edited);
    /// How a time typed into a knob is read: the tempo at the caret.
    [[nodiscard]] virtual core::ValueReading valueReading() const;
    /// Effect `id`'s parameters `values` set as one undo step named `name`
    /// ("Apply preset", "Change effect" for A/B). Returns whether the song
    /// changed. An editor that offers presets answers it.
    virtual bool writeValues(core::EffectId id, std::span<const core::ParameterValue> values,
                             std::string_view name);
    /// The open effect as A/B keeps it, and the edit that puts it back, one
    /// "Change effect". Returns whether the song changed.
    [[nodiscard]] virtual EffectSetting openSetting() const;
    virtual bool writeOpenSetting(const EffectSetting& setting);
    /// Whether effect `id` is on its B setting.
    [[nodiscard]] bool onB(core::EffectId id) const;
    /// What names the place of the effects shown, so that A/B and the preset
    /// chosen stay with an effect of that place ("track:2"); empty for none.
    [[nodiscard]] virtual QString presetPlace() const { return {}; }
    /// Another song is shown: lets go of the presets listed and heard. What is
    /// kept of each effect stays with its song (SongMemory).
    void forgetPresets();
    /// Hands playback `values` for effect `id` as previews, each parameter
    /// whose value differs from the song's or was handed before in this
    /// preview (`heard`, one a parameter, grown as needed).
    void hearValues(core::EffectId id, std::span<const double> values, std::vector<bool>& heard);
    /// Ends the previews `heard` of effect `id` (hearEnd()), `edited` when an
    /// edit keeps what was heard.
    void endHearing(core::EffectId id, std::vector<bool>& heard, bool edited);

    // ---- What an editor tells the base --------------------------------------------
    /// The rows the list shows now, one for each effect of the place shown, in
    /// its order. A place shown that is not the one before (`placeMoved`)
    /// makes the cards afresh, and `placeShown` runs between the list and the
    /// current card being reset; otherwise an effect added, taken out or moved
    /// is told as one, the rows that differ one by one, and the current card
    /// and the open view stay on their effects (ADR-0415).
    void showRows(std::vector<Row> rows, bool placeMoved,
                  const std::function<void()>& placeShown = {});
    /// The effect ends of every parameter macro `macro` of effect `id` moves or
    /// sets (hearEnd()).
    void endMacroHearing(core::EffectId id, const core::Macro& macro, bool edited);
    /// The row of the effect of identifier `id`; -1 for none.
    [[nodiscard]] int rowOfId(core::EffectId id) const noexcept;
    [[nodiscard]] core::EffectId openEffectId() const noexcept { return openId_; }
    /// The marks of the open effect's parameters, by place, as openMarks says
    /// them; none by default. An editor with marks answers them here, and tells
    /// the views through setMarks().
    void setMarks(QVariantList marks);
    /// The parameters the pointer's macro lights in the open view.
    void setLit(QVariantList lit);

private:
    /// The macros of `row` as the card's knobs read them: a list of maps of
    /// `name`, `place` (-1: not a parameter), `macroPlace`, `effectId`,
    /// `position`, `initial`, `origin` (where its arc starts), `text` (the
    /// lead's value), and the `min`, `max`, `steps`, `unit` and `choices` of a
    /// knob.
    [[nodiscard]] static QVariantList macrosOf(const Row& row);
    /// Tells the views of `rows`, the effects in the same number as now: a
    /// row moved when one effect alone moved, then the rows that differ; the
    /// whole list again when more changed.
    void syncSameCount(std::vector<Row> rows);
    /// Tells the views that the rows from `first` to `last` stand at another
    /// place (RowRole): a view keeps the number a card was made with.
    void renumbered(int first, int last);
    /// What the current card shows; none without a current effect.
    [[nodiscard]] std::optional<Row> currentRow() const;
    [[nodiscard]] const core::Effect* openEffect() const;
    /// The open effect's parameter at `parameter`; none for one it lacks.
    [[nodiscard]] const core::EffectParameter* openParameter(int parameter) const;
    /// Reads the open effect again: its kind (its sections) and its values.
    void syncOpen(bool placeShown);
    /// The places of section `section` of the open effect's view.
    [[nodiscard]] std::vector<std::size_t> sectionPlaces(int section) const;

    /// The document whose song holds the effects shown (the editor's
    /// "document" property); none for an editor without one.
    [[nodiscard]] ScoreDocument* songDocument() const;
    [[nodiscard]] QString keptKey(core::EffectId id) const;
    /// What is kept of the open effect beyond the song: the preset chosen last
    /// into it and its values then, and A/B. None when nothing is (or `make`).
    [[nodiscard]] const KeptEffect* openKept() const { return keptOf(openId_); }
    [[nodiscard]] const KeptEffect* keptOf(core::EffectId id) const;
    std::shared_ptr<KeptEffect> openKept(bool make);
    /// The player's `file` is gone: no effect of the song has it to write over.
    void forgetFile(const QString& file);
    /// The open effect's values as `values`, one undo step named `name`.
    bool writeOpenValues(std::span<const double> values, std::string_view name);

    EffectPresetStore* store_ = &EffectPresetStore::shared();
    QString openKey_; // keptKey() of the open effect, as last told
    std::vector<EffectPresetStore::Entry> presetList_;
    std::vector<bool> presetHeard_; // the open effect's parameters a preset handed over
    core::EffectId presetHeardId_ = 0;

    std::vector<Row> rows_;
    int current_ = -1;
    core::EffectId currentId_ = 0;
    // The full view: the effect open, by its identifier, the kind its
    // sections were made for, and what the view reads.
    core::EffectId openId_ = 0;
    QVariantList lit_;
    QVariantList openMarks_;
    std::optional<core::EffectKind> openKind_;
    QVariantList openSections_;
    mutable QVariantList openPages_; // made the first time something asks
    QVariantList openValues_;
    bool openBypassed_ = false;
    double openWhole_ = 0.0; // the seconds a whole note lasts, for a delay or a reverb
};

} // namespace ghostnote::app
