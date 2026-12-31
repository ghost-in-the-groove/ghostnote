// SPDX-License-Identifier: AGPL-3.0-or-later
// A track's guitar rig as the Rig tab shows and edits it (ADR-0441): the blocks
// of the rig in force at the caret, one row a block, in the order they run.
#pragma once

#include <ghostnote/audio/rig_knob.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include "audio_controller.hpp"
#include "effect_editor.hpp"
#include "rig_files.hpp"
#include "rig_strip.hpp"
#include "rig_strip_model.hpp"
#include "score_document.hpp"
#include <QHash>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace ghostnote::app {

class RigCosts;

/// One rig of the caret's track, read and edited: the lower panel's Rig tab
/// and the commands of Track ▸ Rig (ADR-0441).
///
/// It is a list of the rig's blocks, in the rig's own order, whose rows change
/// one by one, so that the card of a block stays while another is edited; the
/// strip's sections (section()) read them in the order of rigStrip(). It shows
/// the rig in force at the caret's measure, or the one the player chose from
/// the track's, until the caret moves to another rig's stretch or another
/// track. Every edit is one of core's edits of a rig, one undo step through the
/// document, which hands the edited song to playback; one the song refuses
/// says why through the document's editFailed(). A knob being dragged is
/// handed to playback through ScoreDocument::previewRig() and only that: its
/// edit is made first and it is let go after, and it is let go too when the
/// drag is given up, when its view goes, when the rig shown changes and when
/// the editor goes. Without a document, a song or a rig it is empty and its
/// edits do nothing. What the frame reads and writes of a block is the base's
/// (EffectEditor).
///
/// Macros and snapshots (ADR-0441, section 5). The row of snapshots says Rig or
/// one snapshot of the rig, the one the rig change in force at the caret names
/// unless the player picked another, and every card and knob shows the rig's
/// values as that snapshot has them. A knob turned with a snapshot shown is
/// written into the snapshot, one undo step, whatever it cannot hold going to
/// the rig; a macro the same. A snapshot picked that the song does not play at
/// the caret is heard in its place through the audition of the audio
/// controller, a rig and a snapshot asked for again at every change of what is
/// shown, because while an audition is on the song's rig is not what plays:
/// a knob turned there is heard by asking for the audition again with the value
/// in the rig it is made of, which the audition's own wait of 120 ms spaces.
class RigEditor : public EffectEditor {
    Q_OBJECT
    QML_ELEMENT
    /// What the tab says of the rig's cost, clips and level (ADR-0441, section
    /// 8); made with the editor, and reads nothing until the tab asks.
    Q_PROPERTY(ghostnote::app::RigCosts* costs READ costs CONSTANT)
    Q_PROPERTY(ghostnote::app::ScoreDocument* document READ document WRITE setDocument NOTIFY
                   documentChanged)
    /// Whether it shows a track: a song is open with the caret on one.
    Q_PROPERTY(bool ready READ ready NOTIFY placeChanged)
    /// Whether the track has a rig to show.
    Q_PROPERTY(bool hasRig READ hasRig NOTIFY placeChanged)
    /// The track whose rig it shows; -1 for none.
    Q_PROPERTY(int track READ track NOTIFY placeChanged)
    /// The identifier of the rig shown, and its name and trim in dB; 0, empty
    /// and 0 for none.
    Q_PROPERTY(int rigId READ rigId NOTIFY placeChanged)
    Q_PROPERTY(QString rigName READ rigName NOTIFY rigsChanged)
    Q_PROPERTY(double trim READ trim NOTIFY rigsChanged)
    /// The track's rigs, in its order, each a map of `id`, `name`, `note`
    /// (where it first plays from, or "not used yet"), `shown` and `playing`
    /// (the one in force at the caret).
    Q_PROPERTY(QVariantList rigs READ rigs NOTIFY rigsChanged)
    /// Whether the rig holds as many blocks as one may.
    Q_PROPERTY(bool full READ full NOTIFY countChanged)
    /// The most blocks a rig holds (core::kMaxRigBlocks).
    Q_PROPERTY(int most READ most CONSTANT)
    /// The rigs that come with the program, as a track with none offers them:
    /// each a map of `name` (as the command line names it), `title` and
    /// `description`.
    Q_PROPERTY(QVariantList builtins READ builtins CONSTANT)
    /// The kinds of block the board's bar and Track ▸ Rig offer, by category:
    /// each a map of `title` and `kinds` (each a map of `kind` and `name`).
    Q_PROPERTY(QVariantList blockCategories READ blockCategories CONSTANT)
    /// The view kept from one run to the next: "quick:<identifier>" of the
    /// open block under the strip, or empty for none, "board:<identifier>"
    /// or "free:<identifier>" (0 for no block open). Setting it opens that
    /// block of the rig shown, on the face it names.
    Q_PROPERTY(QString view READ view WRITE setView NOTIFY viewChanged)
    /// Whether the board shows the rig in the strip's place (ADR-0441, section
    /// 6): "Edit rig". Switching face is no edit; both read these rows.
    Q_PROPERTY(bool board READ board WRITE setBoard NOTIFY boardChanged)
    Q_PROPERTY(bool freeView READ freeView WRITE setFreeView NOTIFY boardChanged)
    Q_PROPERTY(bool direct READ direct WRITE setDirect NOTIFY directChanged)
    /// Whether some block of the rig shown stands where the player put it, so
    /// that "Lay out again" has something to forget.
    Q_PROPERTY(bool canLayOut READ canLayOut NOTIFY layoutChanged)
    /// The audio controller that hears a snapshot picked in place of the one
    /// the song plays (ADR-0441, section 5); without one a pick is shown and
    /// not heard.
    Q_PROPERTY(AudioController* audio READ audio WRITE setAudio NOTIFY audioChanged)
    /// The rig's snapshots in the order of their slots, each a map of `slot`,
    /// `name`, `shown` (the one the strip shows) and `playing` (the one the
    /// song plays at the caret).
    Q_PROPERTY(QVariantList snapshots READ snapshots NOTIFY snapshotsChanged)
    /// The slot of the snapshot shown; -1 for the rig as it stands, and its name.
    Q_PROPERTY(int snapshot READ snapshot NOTIFY snapshotsChanged)
    Q_PROPERTY(QString snapshotName READ snapshotName NOTIFY snapshotsChanged)
    /// "Heard instead of <what the song plays>" while a snapshot (or the rig)
    /// the song does not play at the caret is heard in its place; empty
    /// otherwise.
    Q_PROPERTY(QString heardInstead READ heardInstead NOTIFY snapshotsChanged)
    /// Whether a snapshot can be stored, and why not when it cannot.
    Q_PROPERTY(bool canStore READ canStore NOTIFY snapshotsChanged)
    Q_PROPERTY(QString storeReason READ storeReason NOTIFY snapshotsChanged)
    /// The rig's macros in the order of their slots, each as a knob reads it
    /// (a map of `name`, `rigKnob` "macro", `slot`, `position`, `initial`,
    /// `origin`, `min`, `max`, `steps`, `unit`, `choices`, `place` -1 and
    /// `mark`), as the snapshot shown has them; and the trim's knob.
    Q_PROPERTY(QVariantList macros READ macros NOTIFY macrosChanged)
    Q_PROPERTY(QVariantMap trimKnob READ trimKnob NOTIFY macrosChanged)
    /// Whether the knob touched last holds its own value in the snapshot shown
    /// (it can be taken back), and whether it can be given to the whole rig.
    Q_PROPERTY(bool touchedHeld READ touchedHeld NOTIFY marksChanged)
    Q_PROPERTY(bool touchedGives READ touchedGives NOTIFY marksChanged)
    /// Whether the browser of rigs is open over the strip (ADR-0441, section
    /// 4), and whether it opened to save the rig shown into the player's own.
    /// The window's one place for it, so that the tab, the menu and the palette
    /// agree; the browser itself is made by the tab while this is true.
    Q_PROPERTY(bool browsing READ browsing WRITE setBrowsing NOTIFY browsingChanged)
    Q_PROPERTY(bool saving READ saving NOTIFY browsingChanged)
    /// What the last change of rig says the player should know (the lanes that
    /// went with it, what a file lost on reading); empty for none. It goes when
    /// the caret moves to another track or rig, after a while, or when
    /// dismissed.
    Q_PROPERTY(QString notice READ notice NOTIFY noticeChanged)
    /// The files the rig's blocks carry: loaded, described and found again
    /// (ADR-0441, section 7), made the first time it is asked for.
    Q_PROPERTY(ghostnote::app::RigFiles* files READ files CONSTANT)

public:
    explicit RigEditor(QObject* parent = nullptr);
    [[nodiscard]] RigFiles* files();
    ~RigEditor() override;

    [[nodiscard]] ScoreDocument* document() const noexcept { return document_; }
    void setDocument(ScoreDocument* document);
    [[nodiscard]] bool ready() const noexcept { return ready_; }
    [[nodiscard]] bool hasRig() const noexcept { return shown_.has_value(); }
    [[nodiscard]] int track() const noexcept;
    [[nodiscard]] int rigId() const noexcept;
    [[nodiscard]] QString rigName() const;
    [[nodiscard]] double trim() const;
    [[nodiscard]] QVariantList rigs() const { return rigs_; }
    [[nodiscard]] bool full() const noexcept {
        return static_cast<std::size_t>(count()) >= core::kMaxRigBlocks;
    }
    [[nodiscard]] static int most() noexcept { return static_cast<int>(core::kMaxRigBlocks); }
    [[nodiscard]] static QVariantList builtins();
    [[nodiscard]] static QVariantList blockCategories();
    [[nodiscard]] QString view() const;
    void setView(const QString& view);
    [[nodiscard]] bool board() const noexcept { return board_; }
    void setBoard(bool board);
    [[nodiscard]] bool freeView() const noexcept { return freeView_; }
    void setFreeView(bool free);

    /// The free view uses stable block identifiers. Zero and -1 are the input and output.
    Q_INVOKABLE [[nodiscard]] QVariantList surfaceCables() const;
    /// What a view keeps of its own for a rig, such as where its boxes were
    /// put by hand: never in the song, held as long as the editor. lookKey()
    /// names the rig shown, another for each song opened.
    Q_INVOKABLE [[nodiscard]] QString lookKey() const;
    Q_INVOKABLE void keepLook(const QString& key, const QString& name, const QVariantMap& look);
    Q_INVOKABLE [[nodiscard]] QVariantMap keptLook(const QString& key, const QString& name) const;
    Q_INVOKABLE [[nodiscard]] int surfaceTarget(const QString& kind) const;
    Q_INVOKABLE [[nodiscard]] static QVariantList cabinets();
    Q_INVOKABLE bool chooseCabinet(int index);
    /// The captures that come with the app (ADR-0521), and one of them played:
    /// an amplifier's in the place of the rig's amplifier, be it an amp block
    /// or another capture, and a pedal's in the place of another pedal's
    /// capture; else in a new block.
    Q_INVOKABLE [[nodiscard]] static QVariantList captures();
    Q_INVOKABLE bool chooseCapture(int index);
    /// The amp block to give a circuit to: the one there is, or the capture
    /// that stands in for it made an amp, or a new one; 0 when refused.
    Q_INVOKABLE int ampForCircuit();
    Q_INVOKABLE [[nodiscard]] QVariantMap surfaceFace(int block) const;
    /// Whether block `block` of the rig shown stands on its B setting, open or
    /// not (abSide() answers for the open one only).
    Q_INVOKABLE [[nodiscard]] bool isOnB(int block) const;
    Q_INVOKABLE bool setCircuit(int block, int circuit);
    /// Insert a kind or move an existing block onto one particular cable.
    Q_INVOKABLE bool patchCable(int cable, const QString& kind, int moving);
    [[nodiscard]] bool direct() const noexcept { return direct_; }
    void setDirect(bool direct);
    [[nodiscard]] bool canLayOut() const noexcept { return canLayOut_; }
    /// The rig shown, as the song holds it now, for the board to lay out; none
    /// for a track with no rig. Valid until the song changes.
    [[nodiscard]] const core::Rig* boardRig() const { return rigNow(); }
    [[nodiscard]] AudioController* audio() const noexcept { return audio_; }
    [[nodiscard]] RigCosts* costs() const noexcept { return costs_; }
    void setAudio(AudioController* audio);
    [[nodiscard]] QVariantList snapshots() const { return snapshots_; }
    [[nodiscard]] int snapshot() const noexcept { return snapshot_ ? *snapshot_ : -1; }
    [[nodiscard]] QString snapshotName() const;
    [[nodiscard]] QString heardInstead() const { return instead_; }
    [[nodiscard]] bool canStore() const;
    [[nodiscard]] QString storeReason() const;
    [[nodiscard]] QVariantList macros() const { return macros_; }
    [[nodiscard]] QVariantMap trimKnob() const { return trimKnob_; }
    [[nodiscard]] bool touchedHeld() const;
    [[nodiscard]] bool touchedGives() const;
    [[nodiscard]] bool browsing() const noexcept { return browsing_; }
    void setBrowsing(bool on);
    [[nodiscard]] bool saving() const noexcept { return browsing_ && saving_; }

    [[nodiscard]] QString notice() const { return notice_; }
    Q_INVOKABLE void clearNotice();
    /// Tells the player what a change of rig did: `lanes` lanes of the old rig
    /// went with it, and `message` (a file's warnings) when it has one.
    void announceChange(std::size_t lanes, const QString& message = {});
    /// The rig shown, as the song holds it; none for a track with no rig.
    [[nodiscard]] std::optional<core::Rig> shownRig() const;

    /// Opens the browser of rigs; with `save` its form to save the rig shown
    /// into the player's own comes first. Does nothing with no track.
    Q_INVOKABLE void browse(bool save = false);

    /// The model of section `part` of the strip (StripSection), made the
    /// first time it is asked for and kept; it follows the rig from then on.
    /// Null for a section there is not.
    Q_INVOKABLE ghostnote::app::RigStripModel* section(int part);
    /// The kinds the "+" of section `part` offers: each a map of `kind` (its
    /// name in the native format) and `name` (as the window writes it).
    Q_INVOKABLE [[nodiscard]] static QVariantList kindsOf(int part);

    /// Puts a block of `kind` (its name in the native format), every parameter
    /// at its default, at the end of section `part` of the strip (an octaver
    /// or a whammy pedal at the rig's input): "Add block". It becomes the
    /// current one. Returns whether it was added.
    Q_INVOKABLE bool add(const QString& kind, int part);
    /// Takes block `row` out: "Remove block".
    Q_INVOKABLE void remove(int row);
    /// Forgets where the player put the blocks on the board, which lays them
    /// out again: "Lay out rig". Returns whether it changed anything.
    Q_INVOKABLE bool layOut();
    /// What a gesture of the board or a command of Track ▸ Rig asks of the
    /// rig's graph (ADR-0441, section 6): each is one of core's edits of a
    /// rig, one undo step, the same call whoever asks. Blocks and cables are
    /// named as the rig names them. A cable is the one block `into` takes
    /// (core::RigCable, its source and the input it enters); with `into` none
    /// the cable is the one that goes into the rig's output, which no block
    /// takes.
    struct BoardEdit {
        enum class Kind : std::uint8_t {
            Insert,       ///< a block of `effect` into the cable
            MoveOnto,     ///< `block`, taken out of its place, into the cable
            Connect,      ///< the cable added into `into`
            MoveCableEnd, ///< the cable of `into` now enters `to`, at input `toPort`
            RemoveCable,  ///< the cable of `into` taken away
            AddPath,      ///< a split before `block` and a mix after `last`
            Place,        ///< `block` at `cell`, or where the board lays it out
            Remove,       ///< `block` taken out, its neighbours joined
        };
        Kind kind = Kind::Insert;
        core::EffectKind effect = core::EffectKind::Utility;
        core::RigBlockId block = 0;
        core::RigBlockId last = 0;
        std::optional<core::RigBlockId> into = std::nullopt;
        core::RigCable cable{};
        core::RigBlockId to = 0;
        std::uint8_t toPort = 0;
        std::optional<core::BoardCell> cell = std::nullopt;
    };
    /// Whether an edit would change the rig and, when the song would refuse
    /// it, why (core's reason, as a sentence); nothing is changed.
    struct BoardVerdict {
        bool changes = false;
        QString why;
    };
    [[nodiscard]] BoardVerdict checkBoardEdit(const BoardEdit& wanted) const;
    /// The sentence for a refusal of the rig's rules, in the player's language;
    /// a code the table does not know reads as Other.
    [[nodiscard]] static QString refusalText(core::RigRefusal why);
    /// Makes the edit as one undo step; an edit the song refuses is told
    /// through the document. A block inserted becomes the current one.
    /// Returns whether the song changed.
    bool applyBoardEdit(const BoardEdit& wanted);
    /// Puts a block of `kind` (its name in the native format) after block
    /// `row` of the rig's list: into the cable that leaves its first output;
    /// -1 is after the rig's input and a row at or past the end the cable into
    /// the rig's output: "Add block". It becomes the current one.
    bool addAfter(const QString& kind, int row);
    /// The same after the current block; with none, last.
    Q_INVOKABLE bool addAfterCurrent(const QString& kind);
    /// The blocks the current block may feed besides those it feeds: each a
    /// map of `row`, `id`, `name` and `port` (the input it would enter).
    Q_INVOKABLE [[nodiscard]] QVariantList connectTargets() const;
    /// Connects the current block to block `row`: "Connect blocks". Returns
    /// whether the song changed.
    Q_INVOKABLE bool connectCurrentTo(int row);
    /// Puts a split and a mix around the current block, a path beside it:
    /// "Add path". Returns whether the song changed.
    /// With several blocks chosen (see extendTo), around all of them, from the
    /// first to the last in the rig's order.
    Q_INVOKABLE bool addPathAroundCurrent();
    /// The blocks chosen together as rows of the list, from the first to the
    /// last; -1 for both while one block or none is chosen. A range ends at the
    /// current block and starts where the choice was extended from.
    Q_PROPERTY(int rangeFrom READ rangeFrom NOTIFY rangeChanged)
    Q_PROPERTY(int rangeTo READ rangeTo NOTIFY rangeChanged)
    [[nodiscard]] int rangeFrom() const noexcept;
    [[nodiscard]] int rangeTo() const noexcept;
    /// Makes block `row` the current one and keeps the block that was current
    /// (or the range's start) as the other end of the blocks chosen; a row
    /// that is no block does nothing. Returns whether it did.
    Q_INVOKABLE bool extendTo(int row);
    /// Gives the range up: the current block is the only one chosen.
    Q_INVOKABLE void clearRange();

    /// Moves block `from` to be block `to` of the rig's order, the others
    /// keeping theirs: "Move block". The current block stays current.
    Q_INVOKABLE void move(int from, int to);
    /// Moves block `row` to stand before entry `slot` of section `part` of
    /// the strip, or after the section's last for its count: "Move block".
    Q_INVOKABLE void moveTo(int row, int part, int slot);
    /// Shows rig `rig` of the track, until the caret moves to another rig's
    /// stretch or another track. An identifier the track lacks changes nothing.
    Q_INVOKABLE void showRig(int rig);
    /// Adds the rig that comes with the program called `name` (as the command
    /// line names it) to the caret's track and shows it: "Load rig". Returns
    /// whether it was added.
    Q_INVOKABLE bool loadBuiltin(const QString& name);
    /// Adds `rig` to the caret's track as another rig and shows it: "Load rig".
    /// Returns whether it was added.
    bool addRig(core::Rig rig);
    /// Puts `rig` in the place of the rig shown, which keeps its identifier,
    /// so that the changes of the song that name it stay (core::replaceRig()):
    /// one undo step, "Change rig"; a track with no rig has `rig` added. The
    /// result is the number of lanes of the old rig that went with the change,
    /// or none when the song refused it (the document says why) or there is
    /// no track.
    std::optional<std::size_t> chooseRig(core::Rig rig);
    /// How many lanes chooseRig() with `rig` would take away; 0 for a track
    /// with no rig.
    [[nodiscard]] std::size_t lanesLostBy(const core::Rig& rig) const;
    /// Reads the rig file `path` and chooses its rig (chooseRig()): a map of
    /// `ok`, `message` (why not, translated, or what was lost on reading,
    /// when it was) and `lanes` (how many lanes went).
    Q_INVOKABLE QVariantMap chooseRigFile(const QString& path);

    /// Runs the edit of an equaliser's band as one undo step, writing the
    /// band's values (EffectEditor::editBand()).
    bool editBand(const BandEdit& edit) override;

    // ---- Snapshots (ADR-0441, section 5) ------------------------------------------
    /// Shows snapshot `slot` of the rig, or with -1 the rig as it stands, in
    /// place of the one the caret's rig change names: until the caret moves
    /// to another change or another track, the snapshot is heard instead of
    /// the song's. The one the song plays at the caret asks for no audition.
    Q_INVOKABLE void pickSnapshot(int slot);
    /// Gives the song's own snapshot back: the audition ends.
    Q_INVOKABLE void back();
    /// Writes the change of rig at the caret's measure that plays what is
    /// heard instead: one step, "Change rig changes". Returns whether it did.
    Q_INVOKABLE bool useFromHere();
    /// Stores the rig as it stands in the first free slot and shows it: "Store
    /// snapshot". Returns whether it did.
    Q_INVOKABLE bool storeSnapshot();
    /// Names snapshot `slot` `name`; makes it as the rig stands (it holds
    /// nothing of its own, the changes that name it go on naming it); frees it.
    Q_INVOKABLE void renameSnapshot(int slot, const QString& name);
    Q_INVOKABLE void storeOver(int slot);
    Q_INVOKABLE void clearSnapshot(int slot);
    /// Takes back the touched knob's own value in the snapshot shown, or gives
    /// it to the whole rig (takeBack(), giveToRig()).
    Q_INVOKABLE void takeBackTouched();
    Q_INVOKABLE void giveTouchedToRig();
    /// The pointer is over rig macro `slot`, or left it (-1): the open block's
    /// knobs it moves are lit.
    Q_INVOKABLE void lightRigMacro(int slot);

    // ---- The rig's macros and trim as knobs (EffectEditor) -------------------------
    [[nodiscard]] QString rigKnobText(const QString& knob, int which, double value) const override;
    bool previewRigKnob(const QString& knob, int which, double value) override;
    void endRigKnob(const QString& knob, int which) override;
    void commitRigKnob(const QString& knob, int which, double value) override;
    void takeBack(const QString& knob, int which) override;
    void giveToRig(const QString& knob, int which) override;
    void touchKnob(const QString& knob, int which) override;
    /// The points of the open block's own meters (ADR-0448, ADR-0450): inside
    /// the rig the track plays, never the chain's; none without a rig or a block open.
    [[nodiscard]] QString meterPoint(const QString& chainPoint, const QString& side) const override;
    [[nodiscard]] QString reductionPoint(const QString& chainPoint) const override;

signals:
    void documentChanged();
    /// The blocks chosen together changed.
    void rangeChanged();
    /// The track or the rig shown changed.
    void placeChanged();
    /// The track's rigs, the shown rig's name or its trim changed.
    void rigsChanged();
    void audioChanged();
    /// The snapshots, the one shown or what is heard instead changed.
    void snapshotsChanged();
    /// The rig's macros or its trim, as the snapshot shown has them, changed.
    void macrosChanged();
    void browsingChanged();
    void noticeChanged();
    /// The board is shown or hidden.
    void boardChanged();
    void directChanged();
    /// Whether "Lay out again" has anything to do changed.
    void layoutChanged();
    /// The song was read again and the rows, the rig's name and the rest are
    /// up to date: what the board lays out is the rig as it stands.
    void rigSynced();

public:
    /// A rig's blocks have presets and A/B, and the player's own defaults for
    /// a kind (ADR-0457, ADR-0441 slice 23).
    [[nodiscard]] bool presetsOffered() const override { return true; }
    [[nodiscard]] bool defaultsOffered() const override { return true; }

protected:
    [[nodiscard]] const core::Effect* effectWithId(core::EffectId id) const override;
    bool writeValue(core::EffectId id, std::size_t parameter, double value) override;
    bool writeBypass(core::EffectId id, bool bypassed) override;
    bool writeReset(core::EffectId id, std::span<const std::size_t> places,
                    std::span<const double> to) override;
    bool writeMacro(core::EffectId id, std::size_t macro, double position) override;
    bool writeValues(core::EffectId id, std::span<const core::ParameterValue> values,
                     std::string_view name) override;
    /// With the macros that move the block, as its knobs turn them.
    [[nodiscard]] EffectSetting openSetting() const override;
    bool writeOpenSetting(const EffectSetting& setting) override;
    /// "rig:<track>:<rig>", and ":<snapshot>" while one is shown: a block's
    /// identifier names it only within its rig, and a snapshot has values of its own.
    [[nodiscard]] QString presetPlace() const override;
    bool hearValue(core::EffectId id, std::size_t parameter, double value) override;
    void hearEnd(core::EffectId id, std::size_t parameter, bool edited) override;
    [[nodiscard]] core::ValueReading valueReading() const override;

private:
    /// The rig shown: where its track stands, the track's number (which goes
    /// with it as tracks are added and removed) and its identifier.
    struct Shown {
        std::size_t track = 0;
        std::uint64_t number = 0;
        core::RigId rig = 0;

        friend bool operator==(const Shown&, const Shown&) = default;
    };
    /// "rig:<track>:<rig>", the track by its number.
    [[nodiscard]] QString rigPlace(const Shown& place) const;

    /// What the caret's track plays at the caret: the rig in force and the
    /// snapshot of the change that named it.
    struct Force {
        const core::Rig* rig = nullptr;
        std::optional<std::uint8_t> snapshot;
    };
    [[nodiscard]] static Force forceAt(const core::Track& held, std::size_t measure);
    /// The caret's track and measure when it is on a track, else none.
    [[nodiscard]] Force forceNow() const;
    /// The rig as the player hears it with snapshot `slot` (or none) in force:
    /// its blocks' values and switches as the snapshot and the macros give them.
    [[nodiscard]] static core::Rig viewOf(const core::Rig& rig, std::optional<std::uint8_t> slot);
    /// The rig as the card and knobs show it: the song's, or its view.
    [[nodiscard]] const core::Rig* viewNow() const;

    /// Another song is shown: nothing picked, pinned or opened in the one
    /// before is left.
    void forgetSong();
    /// Reads the song again and tells the views what changed, row by row.
    void sync();
    /// The snapshot of `rig` to show: the one picked while the pick stands, else
    /// the one `force` names. A pick that no longer stands is dropped.
    [[nodiscard]] std::optional<std::uint8_t> snapshotNow(const std::optional<Shown>& shown,
                                                          const core::Rig* rig, const Force& force);
    /// The snapshots, the macros, the marks and the audition, from what sync()
    /// found.
    void syncSnapshots(const core::Rig* rig, const Force& force, std::optional<std::uint8_t> slot);
    void syncMacros(const core::Rig* rig);
    void syncMarks();
    void syncAudition(const core::Rig* rig);
    /// The song's own edit of what a knob writes, as the core command, or null
    /// when nothing would change; it throws what core throws. One that is
    /// refused here (a macro moves the parameter) throws too.
    [[nodiscard]] std::unique_ptr<core::Command>
    valueCommand(const core::Song& song, std::size_t track, core::RigId rig, core::EffectId id,
                 std::size_t parameter, double value) const;
    /// Several of them; what a macro drives stays with the macro. Null when
    /// nothing would change.
    [[nodiscard]] std::unique_ptr<core::Command>
    valuesCommand(const core::Song& song, std::size_t track, core::RigId rig, core::EffectId id,
                  std::span<const core::ParameterValue> values, std::string_view name) const;
    /// All of `setting` put into block `id` as one step.
    [[nodiscard]] std::unique_ptr<core::Command>
    settingCommand(const core::Song& song, std::size_t track, core::RigId rig, core::EffectId id,
                   const EffectSetting& setting, std::string_view name) const;
    [[nodiscard]] std::unique_ptr<core::Command> macroCommand(const core::Song& song,
                                                              std::size_t track, core::RigId rig,
                                                              int slot, double position) const;
    [[nodiscard]] std::unique_ptr<core::Command>
    trimCommand(const core::Song& song, std::size_t track, core::RigId rig, double decibels) const;
    /// The rig as it would be after `make`'s edit, or none when the edit
    /// changes nothing or is refused.
    template <typename Make>
    [[nodiscard]] std::optional<core::Rig> rigAfter(Make make) const;
    /// Hears `heard`, the rig after a knob's edit, in place of the song's:
    /// while a snapshot is heard instead of the song's, by asking for the
    /// audition again; reports whether it did.
    bool hearInAudition(std::optional<core::Rig> heard);
    /// Asks the audio controller for what is shown again, with the rig as the
    /// song holds it, after a drag that was given up.
    void restoreAudition();
    /// A knob held while the audition plays is let go: the audition asked once more first.
    void letGoInAudition();
    /// Whether playback holds a value of a rig's block, or a macro's targets, without a load.
    [[nodiscard]] static bool holds(const core::Rig& rig, core::RigBlockId block,
                                    std::size_t parameter);
    [[nodiscard]] static bool macroHolds(const core::Rig& rig, int macro);
    /// The rig the caret's track shows now, with the song's pinned choice
    /// kept or let go: none for a track with no rig. `onTrack` says whether
    /// the caret is on a track at all.
    [[nodiscard]] std::optional<Shown> shownNow(bool& onTrack);
    /// The number of the track at `track` that lasts while the song is open
    /// (ScoreDocument::trackNumbers()); 0 for none.
    [[nodiscard]] std::uint64_t trackNumber(int track) const;
    /// The rig of the track in force at measure `measure`.
    [[nodiscard]] static const core::Rig* inForceAt(const core::Track& held, std::size_t measure);
    /// The rig shown, as the song now holds it.
    [[nodiscard]] const core::Rig* rigNow() const;
    [[nodiscard]] QVariantList rigsOf(const core::Song& song, std::size_t which,
                                      std::size_t measure) const;
    /// Runs `make`, a core edit of the rig shown, as one undo step; an edit
    /// the song refuses is told through the document. Returns whether the song
    /// changed.
    template <typename Make>
    bool edit(Make make);
    /// The block that is the rig's amplifier (an amp, or a capture but a
    /// pedal's), or with `pedal` one that plays a pedal's capture: the one
    /// open, else the first, or 0.
    [[nodiscard]] core::RigBlockId standIn(bool pedal) const;
    /// `asset`, one that comes with the app, in block `id`, or for 0 in a new
    /// block in front of the section `before`; the block played then shown.
    bool playBuiltin(core::RigBlockId id, std::shared_ptr<const core::Asset> asset,
                     StripSection before);
    /// Gives the strips' sections the entries of the rig as it stands.
    void refreshStrip();
    /// Lets playback hear the song's values again for every knob held.
    void letAllGo();
    /// The identifier of the block at place `place` of the rig, or none.
    [[nodiscard]] std::optional<core::RigBlockId> blockAt(std::size_t place) const;

    RigCosts* costs_ = nullptr; ///< a child, made by the constructor
    /// The block a range was extended from, 0 for none; set while it extends.
    core::RigBlockId rangeStart_ = 0;
    bool extending_ = false;
    QPointer<ScoreDocument> document_;
    bool ready_ = false;
    int track_ = -1;
    std::optional<Shown> shown_;
    bool givenUp_ = false; // what waits is of a rig or snapshot that went: edit() takes nothing
    // The rig the player chose from the track's: it stays while the caret
    // stays on the same track and the same rig's stretch.
    std::optional<Shown> pinned_;
    core::RigId pinnedOver_ = 0;
    QVariantList rigs_;
    QString name_;
    double trim_ = 0.0;
    std::array<RigStripModel*, kStripSections> strips_{};
    // The knobs handed to playback and not yet let go.
    std::vector<audio::RigKnob> held_;

    // ---- Snapshots -----------------------------------------------------------------
    // What the player picked in the row of snapshots: the snapshot (none for
    // the rig as it stands) over what the caret's change named, for the rig and
    // the track it was picked on. It goes when the caret moves to another
    // change, another rig or track, and when another song opens.
    struct Pick {
        std::optional<std::uint8_t> slot;
        Shown shown;
        core::RigId over = 0;
        std::optional<std::uint8_t> overSnapshot;
    };
    std::optional<Pick> pick_;
    // The snapshot shown, and the one the song plays at the caret for the rig
    // shown (none when it is another rig or the change names none).
    std::optional<std::uint8_t> snapshot_;
    std::optional<std::uint8_t> forced_;
    // What the row says of the snapshot heard instead, empty for none.
    QString instead_;
    QVariantList snapshots_;
    QVariantList macros_;
    QVariantMap trimKnob_;
    // The shown rig with the snapshot's values, while it differs from the song's
    // (the rig has macros or a snapshot is shown).
    std::optional<core::Rig> view_;
    // The knob touched last: its kind ("" for a parameter of the open block)
    // and its place or slot.
    QString touchedKnob_;
    int touchedWhich_ = -1;
    bool touched_ = false;

    // The views' own, by lookKey() and name.
    QHash<QString, QVariantMap> looks_;
    bool board_ = false;
    bool freeView_ = false;
    bool direct_ = false;
    bool canLayOut_ = false;
    bool browsing_ = false;
    bool saving_ = false;
    QString notice_;
    QTimer noticeTimer_;

    // ---- The audition of what is heard instead --------------------------------------
    QPointer<AudioController> audio_;
    RigFiles* files_ = nullptr; // child; made by files()
    // This editor asked for an audition and has not given it up.
    bool audioAsked_ = false;
    // A knob is being heard through the audition: no other request replaces it.
    int hearingAudition_ = 0;
};

} // namespace ghostnote::app
