// SPDX-License-Identifier: AGPL-3.0-or-later
// A track's guitar rig as the Rig tab shows and edits it (ADR-0441): the blocks
// of the rig in force at the caret, one row a block, in the order they run.
#pragma once

#include <ghostnote/audio/rig_knob.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include "effect_editor.hpp"
#include "rig_strip.hpp"
#include "rig_strip_model.hpp"
#include "score_document.hpp"
#include <QPointer>
#include <QString>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace ghostnote::app {

/// One rig of the caret's track, read and edited: the lower panel's Rig tab
/// and the commands of Sound ▸ Rig (ADR-0441).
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
class RigEditor : public EffectEditor {
    Q_OBJECT
    QML_ELEMENT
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
    /// The view kept from one run to the next: "quick:<identifier>" of the
    /// open block, or empty for none. Setting it opens that block of the rig
    /// shown.
    Q_PROPERTY(QString view READ view WRITE setView NOTIFY viewChanged)

public:
    explicit RigEditor(QObject* parent = nullptr);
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
    [[nodiscard]] QString view() const;
    void setView(const QString& view);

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

    /// Runs the edit of an equaliser's band as one undo step, writing the
    /// band's values (EffectEditor::editBand()).
    bool editBand(const BandEdit& edit) override;

signals:
    void documentChanged();
    /// The track or the rig shown changed.
    void placeChanged();
    /// The track's rigs, the shown rig's name or its trim changed.
    void rigsChanged();

protected:
    [[nodiscard]] const core::Effect* effectWithId(core::EffectId id) const override;
    bool writeValue(core::EffectId id, std::size_t parameter, double value) override;
    bool writeBypass(core::EffectId id, bool bypassed) override;
    bool writeReset(core::EffectId id, std::span<const std::size_t> places) override;
    bool writeMacro(core::EffectId id, std::size_t macro, double position) override;
    bool hearValue(core::EffectId id, std::size_t parameter, double value) override;
    void hearEnd(core::EffectId id, std::size_t parameter, bool edited) override;
    [[nodiscard]] core::ValueReading valueReading() const override;

private:
    /// The rig shown: its track and its identifier.
    struct Shown {
        std::size_t track = 0;
        core::RigId rig = 0;

        friend bool operator==(const Shown&, const Shown&) = default;
    };

    /// Reads the song again and tells the views what changed, row by row.
    void sync();
    /// The rig the caret's track shows now, with the song's pinned choice
    /// kept or let go: none for a track with no rig. `onTrack` says whether
    /// the caret is on a track at all.
    [[nodiscard]] std::optional<Shown> shownNow(bool& onTrack);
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
    /// Gives the strips' sections the entries of the rig as it stands.
    void refreshStrip();
    /// Lets playback hear the song's values again for every knob held.
    void letAllGo();
    /// The identifier of the block at place `place` of the rig, or none.
    [[nodiscard]] std::optional<core::RigBlockId> blockAt(std::size_t place) const;

    QPointer<ScoreDocument> document_;
    bool ready_ = false;
    int track_ = -1;
    std::optional<Shown> shown_;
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
};

} // namespace ghostnote::app
