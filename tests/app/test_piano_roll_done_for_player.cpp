// SPDX-License-Identifier: AGPL-3.0-or-later
// End-to-end verification of the piano roll "done for the player" behaviour:
// automatic string/fret placement, written ties/rests/beams, zoom- and
// tuplet-adaptive grids, auto-revealed track lanes, and preservation of every
// manual player choice across subsequent edits.
#include <ghostnote/audio/recording_sync.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/duration.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/piano_roll.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/signature.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>
#include <ghostnote/notation/display_list.hpp>

#include "caret_editor.hpp"
#include "lower_panel.hpp"
#include "mix_lane.hpp"
#include "notes_lane.hpp"
#include "notes_lane_item.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include "symbols_on.hpp"
#include <QColor>
#include <QCoreApplication>
#include <QImage>
#include <QPainter>
#include <QQuickWindow>
#include <QSizeF>
#include <QString>
#include <QVariantList>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <memory>
#include <optional>
#include <ranges>
#include <utility>
#include <vector>

namespace {

using ghostnote::app::LowerLanes;
using ghostnote::app::MixLanePlace;
using ghostnote::app::mixLanePlaceAt;
using ghostnote::app::NoteBar;
using ghostnote::app::notesLaneCellAt;
using ghostnote::app::notesLaneRows;
using ghostnote::app::notesLaneSnapStep;
using ghostnote::app::NotesLaneView;
using ghostnote::app::PitchRow;
using ghostnote::app::PlayedTime;
using ghostnote::app::ScoreDocument;
using ghostnote::app::TimeAxis;
using ghostnote::app::TimeWindow;
using ghostnote::app::testing::putSymbol;
using ghostnote::app::testing::SongToEdit;
using ghostnote::app::testing::takeSymbol;
using ghostnote::audio::RecordingSettings;
using ghostnote::audio::Sequence;
using ghostnote::core::Beat;
using ghostnote::core::ChainPlace;
using ghostnote::core::Clef;
using ghostnote::core::Duration;
using ghostnote::core::Effect;
using ghostnote::core::EffectChange;
using ghostnote::core::EffectKind;
using ghostnote::core::EqParameter;
using ghostnote::core::Finger;
using ghostnote::core::Fraction;
using ghostnote::core::Instrument;
using ghostnote::core::InstrumentKind;
using ghostnote::core::KeySignature;
using ghostnote::core::Note;
using ghostnote::core::NoteEffect;
using ghostnote::core::NoteTiming;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::ReplaceSong;
using ghostnote::core::RollNoteRef;
using ghostnote::core::SetEffects;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::TimeSignature;
using ghostnote::core::Track;
using ghostnote::core::Tuning;
using ghostnote::core::Tuplet;
using ghostnote::core::Voice;
using ghostnote::notation::DisplayList;
using ghostnote::notation::Role;

void paintNotesView(NotesLaneView& view, int width, int height) {
    QImage surface(width, height, QImage::Format_ARGB32_Premultiplied);
    surface.fill(Qt::white);
    QPainter painter(&surface);
    view.paint(&painter);
}

const NoteBar* findBarForMidi(const NotesLaneView& view, int midiKey) {
    for (const NoteBar& bar : view.bars()) {
        if (!bar.ghost && bar.key == midiKey) {
            return &bar;
        }
    }
    return nullptr;
}

} // namespace

TEST_CASE("Piano roll done for the player: string and fret chosen and manual choice kept",
          "[app][lower][piano_roll]") {
    SongToEdit loaded("new");
    ScoreDocument& doc = loaded.score;

    // 1. Capo-aware automatic string/fret placement in ScoreDocument + NotesLaneView.
    REQUIRE(doc.setTrackTuning(0, QStringLiteral("E2 A2 D3 G3 B3 E4"), 2, false) >= 0);
    REQUIRE(loaded.laidOut());

    // E4 (MIDI 64): with capo 2, string 1 open is F#4 (66), so string 2 (B3+2=61) fret 3 is chosen.
    doc.addRollNoteAt(0, 0, 0, 0, 0, 1, 64);
    REQUIRE(loaded.laidOut());
    {
        const Note& placed = doc.song()->track(0).staff(0).measure(0).voices[0].beats[0].notes[0];
        REQUIRE(placed.position.has_value());
        CHECK(placed.position->string == 2);
        CHECK(placed.position->fret == 3);
    }

    // Remove capo (back to standard tuning) and verify automatic choice + manual override.
    doc.undo();
    REQUIRE(loaded.laidOut());
    doc.undo();
    REQUIRE(loaded.laidOut());
    REQUIRE(doc.song()->track(0).staff(0).capo() == 0);

    doc.addRollNoteAt(0, 0, 0, 0, 0, 1, 64);
    REQUIRE(loaded.laidOut());
    {
        const Note& placed = doc.song()->track(0).staff(0).measure(0).voices[0].beats[0].notes[0];
        REQUIRE(placed.position.has_value());
        CHECK(placed.position->string == 1);
        CHECK(placed.position->fret == 0);
    }

    QQuickWindow window;
    TimeAxis axis;
    axis.setSequence(doc.sequence(), doc.sequenceSong());
    QObject::connect(&doc, &ScoreDocument::sequenceChanged, &axis,
                     [&] { axis.setSequence(doc.sequence(), doc.sequenceSong()); });
    axis.setWidth(700.0);
    axis.showWholeSong();

    NotesLaneView notesView(window.contentItem());
    notesView.setSize(QSizeF(700.0, 220.0));
    notesView.setTrackHues({QVariant::fromValue(QColor(0x17, 0x8f, 0x86))});
    notesView.setAxis(&axis);
    notesView.setDocument(&doc);
    notesView.centreOnCaret();
    notesView.setVisible(true);
    paintNotesView(notesView, 700, 220);

    // 2. Player changes string by hand -> string 2, fret 5.
    doc.shiftRollString(false);
    REQUIRE(loaded.laidOut());
    {
        const Note& shifted = doc.song()->track(0).staff(0).measure(0).voices[0].beats[0].notes[0];
        REQUIRE(shifted.position.has_value());
        CHECK(shifted.position->string == 2);
        CHECK(shifted.position->fret == 5);
    }
    paintNotesView(notesView, 700, 220);
    const NoteBar* barAfterShift = findBarForMidi(notesView, 64);
    REQUIRE(barAfterShift != nullptr);
    CHECK(barAfterShift->string == 2);
    CHECK(barAfterShift->fret == 5);

    // 3. Subsequent edits keep the player's chosen string and fret:
    //    (a) lengthening across barline into measure 1;
    doc.setMeasureCount(2);
    REQUIRE(loaded.laidOut());
    doc.resizeRollNote(0, 0, 0, 0, 0, 0, 5, 4);
    REQUIRE(loaded.laidOut());
    {
        const Note& head = doc.song()->track(0).staff(0).measure(0).voices[0].beats[0].notes[0];
        const Note& cont = doc.song()->track(0).staff(0).measure(1).voices[0].beats[0].notes[0];
        REQUIRE(head.position.has_value());
        REQUIRE(cont.position.has_value());
        CHECK(head.position->string == 2);
        CHECK(head.position->fret == 5);
        CHECK(cont.effects.tiedFromPrevious);
        CHECK(cont.position->string == 2);
        CHECK(cont.position->fret == 5);
    }

    //    (b) velocity & played timing edits;
    doc.setRollNoteVelocity(0, 0, 0, 0, 0, 0, 108);
    const std::pair timed{RollNoteRef{}, NoteTiming{.startOffset = 24, .playedLength = 420}};
    doc.applyRollTimings({&timed, 1}, QStringLiteral("Change note timing"));
    REQUIRE(loaded.laidOut());
    {
        const Note& note = doc.song()->track(0).staff(0).measure(0).voices[0].beats[0].notes[0];
        REQUIRE(note.position.has_value());
        CHECK(note.position->string == 2);
        CHECK(note.position->fret == 5);
    }

    //    (c) compatible move to offset 1/4 and pitch F4 (MIDI 65, fret 6 on string 2).
    doc.moveRollNote(0, 0, 0, 0, 0, 0, 0, 1, 4, 65);
    REQUIRE(loaded.laidOut());
    {
        const Voice& v0 = doc.song()->track(0).staff(0).measure(0).voices[0];
        REQUIRE(v0.beats.size() >= 2);
        const Note& moved = v0.beats[1].notes[0];
        REQUIRE(moved.position.has_value());
        CHECK(moved.position->string == 2);
        CHECK(moved.position->fret == 6);
    }

    //    (d) finger-locked choice stays put across chooseFrets() and refuses impossible moves.
    putSymbol(doc, "fingering", "1");
    REQUIRE(loaded.laidOut());
    doc.chooseFrets();
    REQUIRE(loaded.laidOut());
    {
        const Note& locked = doc.song()->track(0).staff(0).measure(0).voices[0].beats[1].notes[0];
        REQUIRE(locked.position.has_value());
        CHECK(locked.position->string == 2);
        CHECK(locked.position->fret == 6);
    }

    int failedCount = 0;
    QObject::connect(&doc, &ScoreDocument::editFailed, &doc,
                     [&](const QString& /*message*/) { ++failedCount; });
    const Song beforeRefusedMove = *doc.song();
    doc.moveRollNote(0, 0, 0, 0, 1, 0, 0, 1, 4, 55); // G3 below string 2 (B3)
    CHECK(failedCount == 1);
    CHECK(*doc.song() == beforeRefusedMove);

    // Unlocking finger and moving to G3 (55) automatically picks a reachable lower string.
    takeSymbol(doc, "fingering");
    REQUIRE(loaded.laidOut());
    doc.moveRollNote(0, 0, 0, 0, 1, 0, 0, 1, 4, 55);
    REQUIRE(loaded.laidOut());
    {
        const Note& repitched =
            doc.song()->track(0).staff(0).measure(0).voices[0].beats[1].notes[0];
        REQUIRE(repitched.position.has_value());
        CHECK(repitched.pitch.midiNumber() == 55);
        CHECK(repitched.position->string >= 3);
        const int expectedFret = 55 - doc.song()
                                          ->track(0)
                                          .staff(0)
                                          .tuning()
                                          ->openString(repitched.position->string)
                                          .midiNumber();
        CHECK(repitched.position->fret == expectedFret);
    }
}

TEST_CASE("Piano roll done for the player: ties, rests, and beams written and manual edits kept",
          "[app][lower][piano_roll]") {
    SongToEdit loaded("new");
    ScoreDocument& doc = loaded.score;
    ghostnote::app::CaretEditor& editor = loaded.editor;
    doc.setMeasureCount(2);
    REQUIRE(loaded.laidOut());

    // 1. Adding a note at offset 1/2 automatically writes a leading Half rest.
    doc.addRollNoteAt(0, 0, 0, 0, 1, 2, 60);
    REQUIRE(loaded.laidOut());
    {
        const Voice& v0 = doc.song()->track(0).staff(0).measure(0).voices[0];
        REQUIRE(v0.beats.size() == 2);
        CHECK(v0.beats[0].isRest());
        CHECK(v0.beats[0].duration == Duration(NoteValue::Half));
        CHECK_FALSE(v0.beats[1].isRest());
        CHECK(v0.beats[1].notes[0].pitch.midiNumber() == 60);
    }

    // 2. Lengthening across the barline writes tied continuations in measure 1 and Tie curves.
    doc.resizeRollNote(0, 0, 0, 0, 1, 0, 3, 4);
    REQUIRE(loaded.laidOut());
    {
        const Voice& m0 = doc.song()->track(0).staff(0).measure(0).voices[0];
        const Voice& m1 = doc.song()->track(0).staff(0).measure(1).voices[0];
        REQUIRE(m0.beats.size() == 2);
        CHECK(m0.beats[1].duration == Duration(NoteValue::Half));
        REQUIRE(m1.beats.size() == 1);
        REQUIRE(m1.beats[0].notes.size() == 1);
        CHECK(m1.beats[0].duration == Duration(NoteValue::Quarter));
        CHECK(m1.beats[0].notes[0].effects.tiedFromPrevious);

        const std::shared_ptr<const DisplayList> page0 = doc.page(0);
        REQUIRE(page0 != nullptr);
        const bool hasTieCurve = std::ranges::any_of(
            page0->curves, [](const auto& curve) { return curve.role == Role::Tie; });
        CHECK(hasTieCurve);
    }

    // 3. Moving away leaves exact rests in place so later timing stays intact.
    doc.resizeRollNote(0, 0, 0, 0, 1, 0, 1, 4);
    REQUIRE(loaded.laidOut());
    doc.moveRollNote(0, 0, 0, 0, 1, 0, 0, 1, 4, 64);
    REQUIRE(loaded.laidOut());
    {
        const Voice& m0 = doc.song()->track(0).staff(0).measure(0).voices[0];
        REQUIRE(m0.beats.size() >= 2);
        CHECK(m0.beats[0].isRest());
        CHECK(m0.beats[0].duration == Duration(NoteValue::Quarter));
        CHECK(m0.beats[1].notes[0].pitch.midiNumber() == 64);
    }

    // 4. Adding consecutive eighth notes automatically writes beamed groups in layout.
    doc.resizeRollNote(0, 0, 0, 0, 1, 0, 1, 8);
    REQUIRE(loaded.laidOut());
    CHECK(doc.rollLastDuration() == Duration(NoteValue::Eighth));
    // A note the hand holds on the string of the one before: a tie joins one string.
    doc.addRollNoteAt(0, 0, 0, 0, 3, 8, 63);
    REQUIRE(loaded.laidOut());
    {
        const std::shared_ptr<const DisplayList> page0 = doc.page(0);
        REQUIRE(page0 != nullptr);
        const bool hasMeasure0Beam =
            std::ranges::any_of(page0->beams, [](const auto& beam) { return beam.measure == 0; });
        CHECK(hasMeasure0Beam);
    }

    // 5. Player changes duration/tie by hand and subsequent roll edits keep that choice.
    const int beat2String =
        doc.song()->track(0).staff(0).measure(0).voices[0].beats[2].notes[0].position->string;
    CHECK(doc.caret().beat == 2);
    CHECK(doc.caret().string == beat2String);
    editor.toggleEffect(static_cast<int>(NoteEffect::Tie));
    REQUIRE(loaded.laidOut());
    REQUIRE(doc.song()
                ->track(0)
                .staff(0)
                .measure(0)
                .voices[0]
                .beats[2]
                .notes[0]
                .effects.tiedFromPrevious);

    // Add a separate roll note at offset 3/4 -> manual tie at beat 2 and leading rest at beat 0
    // stay.
    doc.addRollNoteAt(0, 0, 0, 0, 3, 4, 67);
    REQUIRE(loaded.laidOut());
    {
        const Voice& m0 = doc.song()->track(0).staff(0).measure(0).voices[0];
        REQUIRE(m0.beats.size() == 6);
        CHECK(m0.beats[0].isRest());
        CHECK(m0.beats[0].duration == Duration(NoteValue::Quarter));
        REQUIRE(m0.beats[2].notes.size() == 1);
        CHECK(m0.beats[2].notes[0].effects.tiedFromPrevious);
        CHECK(m0.beats[3].isRest());
        CHECK(m0.beats[3].duration == Duration(NoteValue::Quarter));
        REQUIRE(m0.beats[4].notes.size() == 1);
        CHECK(m0.beats[4].notes[0].pitch.midiNumber() == 67);
        CHECK(m0.beats[5].isRest());
        CHECK(m0.beats[5].duration == Duration(NoteValue::Eighth));
    }
}

TEST_CASE("Piano roll done for the player: grid follows zoom and tuplets and manual choices kept",
          "[app][lower][piano_roll]") {
    // Build a 3-measure song: m0 straight 4/4, m1 eighth-triplet 4/4, m2 compound 6/8.
    Song song;
    song.addTrack(Track("Guitar", Instrument{.name = "Guitar", .kind = InstrumentKind::Fretted},
                        {Staff(Clef::Treble8vb, Tuning::standardGuitar())}));
    song.appendMeasures(3);
    song.measureHeader(2).timeSignature = TimeSignature(6, 8);
    const Staff& staff = song.track(0).staff(0);

    // m0: quarter note at 0
    song.track(0).staff(0).measure(0).voices[0].beats = {
        Beat{.duration = Duration(NoteValue::Quarter), .notes = {staff.frettedNote(1, 0)}}};
    // m1: 3 eighth-note triplets + rest of measure
    for (int i = 0; i < 3; ++i) {
        song.track(0).staff(0).measure(1).voices[0].beats.push_back(
            Beat{.duration = Duration(NoteValue::Eighth, 0, Tuplet(3, 2)),
                 .notes = {staff.frettedNote(1, i)}});
    }
    // m2: one eighth note in 6/8
    song.track(0).staff(0).measure(2).voices[0].beats = {
        Beat{.duration = Duration(NoteValue::Eighth), .notes = {staff.frettedNote(1, 0)}}};

    SongToEdit loaded("new");
    ScoreDocument& doc = loaded.score;
    REQUIRE(doc.executeEdit(std::make_unique<ReplaceSong>(song, "Setup grid test")));
    REQUIRE(loaded.laidOut());

    QQuickWindow window;
    TimeAxis axis;
    axis.setSequence(doc.sequence(), doc.sequenceSong());
    QObject::connect(&doc, &ScoreDocument::sequenceChanged, &axis,
                     [&] { axis.setSequence(doc.sequence(), doc.sequenceSong()); });
    axis.setWidth(900.0);

    NotesLaneView notesView(window.contentItem());
    notesView.setSize(QSizeF(900.0, 220.0));
    notesView.setTrackHues({QVariant::fromValue(QColor(0x17, 0x8f, 0x86))});
    notesView.setAxis(&axis);
    notesView.setDocument(&doc);
    notesView.centreOnCaret();
    notesView.setVisible(true);

    // 1. Zoom changes straight 4/4 grid (1/4 -> 1/8 -> 1/16) and tuplet 4/4 grid (1/4 -> 1/12 ->
    // 1/24)
    //    and compound 6/8 grid (3/8 -> 1/8 -> 1/16), consistently across notes_lane & mix_lane.
    {
        const TimeWindow coarse{.start = 0.0, .pixelsPerSecond = 80.0, .width = 1200.0};
        const PlayedTime coarseTime(*doc.sequence(), *doc.sequenceSong(), coarse);
        CHECK(notesLaneSnapStep(coarseTime, 0, 0, 0) == Fraction(1, 4));
        CHECK(notesLaneSnapStep(coarseTime, 1, 0, 0) == Fraction(1, 4));
        CHECK(notesLaneSnapStep(coarseTime, 2, 0, 0) == Fraction(3, 8));

        const TimeWindow medium{.start = 0.0, .pixelsPerSecond = 144.0, .width = 1200.0};
        const PlayedTime medTime(*doc.sequence(), *doc.sequenceSong(), medium);
        CHECK(notesLaneSnapStep(medTime, 0, 0, 0) == Fraction(1, 8));
        CHECK(notesLaneSnapStep(medTime, 1, 0, 0) == Fraction(1, 12));
        CHECK(notesLaneSnapStep(medTime, 2, 0, 0) == Fraction(1, 8));

        const std::vector<PitchRow> rows =
            notesLaneRows(*doc.sequence(), *doc.sequenceSong(), 0, KeySignature{}, false);
        const auto rowIt = std::ranges::find(rows, 64, &PitchRow::key);
        REQUIRE(rowIt != rows.end());
        const double rowY = (static_cast<double>(rowIt - rows.begin()) + 0.5) * 10.0;
        const double m1StartPx = medTime.x(doc.sequence()->measures()[1].start);
        const auto tripCell =
            notesLaneCellAt(medTime, rows, 10.0, 0.0, m1StartPx + 30.0, rowY, 0, 0);
        REQUIRE(tripCell.has_value());
        CHECK(tripCell->measure == 1);
        CHECK(tripCell->step == Fraction(1, 12));
        CHECK(tripCell->offset == Fraction(1, 12));

        const std::optional<MixLanePlace> mixTrip = mixLanePlaceAt(medTime, m1StartPx + 24.0);
        REQUIRE(mixTrip.has_value());
        CHECK(mixTrip->measure == 1);
        CHECK(mixTrip->offset == Fraction(1, 12));

        const TimeWindow fine{.start = 0.0, .pixelsPerSecond = 288.0, .width = 2400.0};
        const PlayedTime fineTime(*doc.sequence(), *doc.sequenceSong(), fine);
        CHECK(notesLaneSnapStep(fineTime, 0, 0, 0) == Fraction(1, 16));
        CHECK(notesLaneSnapStep(fineTime, 1, 0, 0) == Fraction(1, 24));
        CHECK(notesLaneSnapStep(fineTime, 2, 0, 0) == Fraction(1, 16));
    }

    // 2. NotesLaneView keyboard grid moves adapt to TimeAxis zoom and measure tuplets.
    //    Select the first triplet note in measure 1; at 144 px/s, moveSelectionByGrid(1) uses 1/12.
    doc.selectRollNote(0, 0, 1, 0, 0, 0);
    axis.showWholeSong();
    axis.zoomAround(144.0 / axis.pixelsPerSecond(), 0.0);
    REQUIRE(axis.pixelsPerSecond() >= 143.0);
    REQUIRE(axis.pixelsPerSecond() <= 145.0);

    // Move measure 1's first triplet note off into empty tail of m1 (beat 2 is at 1/6; move to 1/4
    // + 1/12 via moveSelectionByGrid from an empty-ahead beat, or resize beat 2 by 1/12).
    doc.selectRollNote(0, 0, 1, 0, 2, 0);
    notesView.resizeSelectionByGrid(1);
    REQUIRE(loaded.laidOut());
    {
        const Beat& b2 = doc.song()->track(0).staff(0).measure(1).voices[0].beats[2];
        // Original 1/12 + grid step 1/12 = 1/6 (quarter-note triplet).
        CHECK(b2.duration.length() == Fraction(1, 6));
    }

    // 3. Manual choices (quantize grid, played-mode free timing, explicit step override) are kept.
    LowerLanes lanes;
    lanes.setQuantizeGridDen(12);
    lanes.setQuantizeStrength(1.0);
    lanes.setQuantizeSwing(0.0);
    lanes.setPlayedMode(true);
    const QString savedState = lanes.state();

    LowerLanes restored;
    restored.setState(savedState);
    CHECK(restored.quantizeGridDen() == 12);
    CHECK(restored.playedMode());

    // In playedMode, NotesLaneView nudges timing off the written grid by hand and keeps it across
    // edits.
    notesView.setPlayedMode(true);
    doc.selectRollNote(0, 0, 0, 0, 0, 0);
    notesView.moveSelectionByGrid(1);
    REQUIRE(loaded.laidOut());
    const NoteTiming manualTiming =
        doc.song()->track(0).staff(0).measure(0).voices[0].beats[0].notes[0].effects.timing;
    CHECK(manualTiming.startOffset > 0);

    notesView.setPlayedMode(false);
    paintNotesView(notesView, 900, 220);
    CHECK(doc.song()->track(0).staff(0).measure(0).voices[0].beats[0].notes[0].effects.timing ==
          manualTiming);

    // Explicit manual quantize grid 1/8T (12) snaps played start onto the player's chosen 1/12
    // grid.
    doc.quantizePlayedStarts(1, restored.quantizeGridDen(), restored.quantizeStrength(),
                             restored.quantizeSwing());
    REQUIRE(loaded.laidOut());
    const std::int16_t quantizedOffset = doc.song()
                                             ->track(0)
                                             .staff(0)
                                             .measure(0)
                                             .voices[0]
                                             .beats[0]
                                             .notes[0]
                                             .effects.timing.startOffset;
    CHECK(quantizedOffset == 0); // 15 ticks < 80 ticks (half of 1/12 = 160 ticks) -> snaps to 0

    // Explicit step override via moveRollSelectionTime keeps exact player-chosen step regardless of
    // zoom.
    doc.selectRollNote(0, 0, 0, 0, 0, 0);
    doc.moveRollSelectionTime(1, 1, 32);
    REQUIRE(loaded.laidOut());
    {
        const Voice& v0 = doc.song()->track(0).staff(0).measure(0).voices[0];
        REQUIRE(v0.beats.size() >= 2);
        CHECK(v0.beats[0].isRest());
        CHECK(v0.beats[0].duration == Duration(NoteValue::ThirtySecond));
    }
}

TEST_CASE(
    "Piano roll done for the player: lanes auto-reveal on track content and keep manual toggles",
    "[app][lower][piano_roll]") {
    SongToEdit loaded("new");
    ScoreDocument& doc = loaded.score;
    doc.addTrack(QStringLiteral("piano"));
    doc.caretToNote(0, 0, 0, 0, 0, 1);
    REQUIRE(loaded.laidOut());

    LowerLanes lanes;
    const QString initialState = lanes.state();
    lanes.syncWithDocument(&doc);
    CHECK(lanes.isShown(QStringLiteral("notes")));
    CHECK(lanes.isShown(QStringLiteral("dynamics")));
    CHECK(lanes.isShown(QStringLiteral("volume")));
    CHECK_FALSE(lanes.isShown(QStringLiteral("pan")));
    CHECK_FALSE(lanes.isShown(QStringLiteral("recording")));

    // Add track-0 volume/pan automation, an automated EQ effect, and a song recording.
    doc.setCaretMix(QStringLiteral("volume"), 0.72);
    doc.setCaretMix(QStringLiteral("pan"), -0.35);
    Effect eq = Effect::of(EffectKind::Equalizer);
    eq.changes = {EffectChange{.measure = 0,
                               .offset = Fraction{},
                               .parameter = EqParameter::of(0, EqParameter::kGain),
                               .value = 3.5,
                               .gradual = false}};
    REQUIRE(doc.executeEdit(
        std::make_unique<SetEffects>(ChainPlace::ofTrack(0), std::vector<Effect>{eq}, "Add EQ")));
    doc.setSongRecording(RecordingSettings{.path = "take.wav"});
    REQUIRE(loaded.laidOut());

    lanes.syncWithDocument(&doc);
    CHECK(lanes.isShown(QStringLiteral("volume")));
    CHECK(lanes.isShown(QStringLiteral("pan")));
    CHECK(lanes.isShown(QStringLiteral("recording")));
    CHECK(lanes.isShown(QStringLiteral("effect:1:band0-gain")));
    // Auto-reveal does not pin manual overrides into persisted state.
    CHECK(lanes.state() == initialState);

    // Switching to empty track 1 folds untouched track lanes while keeping song-wide recording.
    doc.caretToNote(1, 0, 0, 0, 0, 1);
    lanes.syncWithDocument(&doc);
    CHECK_FALSE(lanes.isShown(QStringLiteral("pan")));
    CHECK(lanes.isShown(QStringLiteral("recording")));
    CHECK_FALSE(lanes.isShown(QStringLiteral("effect:1:band0-gain")));

    // Manual overrides on empty track 1 and populated track 0 are kept across switches and reload.
    lanes.show(QStringLiteral("pan"), true);
    doc.caretToNote(0, 0, 0, 0, 0, 1);
    lanes.syncWithDocument(&doc);
    CHECK(lanes.isShown(QStringLiteral("volume")));
    CHECK(lanes.isShown(QStringLiteral("pan")));
    CHECK(lanes.isShown(QStringLiteral("effect:1:band0-gain")));

    lanes.show(QStringLiteral("volume"), false);
    lanes.toggleEffectLane(1, QStringLiteral("band0-gain"));
    CHECK_FALSE(lanes.isShown(QStringLiteral("volume")));
    CHECK_FALSE(lanes.isShown(QStringLiteral("effect:1:band0-gain")));

    // Further edits on track 0 and track switches never override the player's manual choices.
    doc.setCaretMix(QStringLiteral("volume"), 0.85);
    lanes.syncWithDocument(&doc);
    doc.caretToNote(1, 0, 0, 0, 0, 1);
    lanes.syncWithDocument(&doc);
    doc.caretToNote(0, 0, 0, 0, 0, 1);
    lanes.syncWithDocument(&doc);
    CHECK_FALSE(lanes.isShown(QStringLiteral("volume")));
    CHECK_FALSE(lanes.isShown(QStringLiteral("effect:1:band0-gain")));
    CHECK(lanes.isShown(QStringLiteral("pan")));

    // Clearing recording hides untouched recording lane; manual pan stays shown even on track 1.
    doc.setSongRecording(std::nullopt);
    doc.caretToNote(1, 0, 0, 0, 0, 1);
    lanes.syncWithDocument(&doc);
    CHECK_FALSE(lanes.isShown(QStringLiteral("recording")));
    CHECK(lanes.isShown(QStringLiteral("pan")));

    LowerLanes restored;
    restored.setState(lanes.state());
    doc.caretToNote(0, 0, 0, 0, 0, 1);
    restored.syncWithDocument(&doc);
    CHECK_FALSE(restored.isShown(QStringLiteral("volume")));
    CHECK_FALSE(restored.isShown(QStringLiteral("effect:1:band0-gain")));
    CHECK(restored.isShown(QStringLiteral("pan")));
    CHECK_FALSE(restored.isShown(QStringLiteral("recording")));
}
