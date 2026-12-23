// SPDX-License-Identifier: AGPL-3.0-or-later
// Regression tests verifying the piano roll roadmap requirements: shared
// sequence/song references, single-item time-culled painting with zero cursor
// repaints, single-undo drag commits, mix no-relayout, PlayedNote 64-byte size,
// song-driven setup, and effect/timing/velocity preservation across edits.
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/duration.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/piano_roll.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/signature.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>

#include "caret_editor.hpp"
#include "dynamics_lane.hpp"
#include "dynamics_lane_item.hpp"
#include "lower_panel.hpp"
#include "mix_lane.hpp"
#include "mix_lane_item.hpp"
#include "notes_lane.hpp"
#include "notes_lane_item.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include "symbols_on.hpp"
#include <QColor>
#include <QCoreApplication>
#include <QEvent>
#include <QImage>
#include <QMouseEvent>
#include <QPainter>
#include <QPointF>
#include <QQuickWindow>
#include <QSizeF>
#include <QString>
#include <QVariantList>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <vector>

namespace {

using ghostnote::app::DynamicsLaneGeometry;
using ghostnote::app::dynamicsLaneGeometry;
using ghostnote::app::DynamicsLaneView;
using ghostnote::app::dynamicsVelocityY;
using ghostnote::app::kDynamicsMarkBand;
using ghostnote::app::LaneWork;
using ghostnote::app::LowerLanes;
using ghostnote::app::maxNoteDuration;
using ghostnote::app::MixLaneGeometry;
using ghostnote::app::mixLaneGeometry;
using ghostnote::app::MixLaneView;
using ghostnote::app::NoteBar;
using ghostnote::app::NotesLaneGeometry;
using ghostnote::app::notesLaneGeometry;
using ghostnote::app::notesLaneRows;
using ghostnote::app::NotesLaneView;
using ghostnote::app::PitchRow;
using ghostnote::app::PlayedTime;
using ghostnote::app::ScoreDocument;
using ghostnote::app::TimeAxis;
using ghostnote::app::TimeWindow;
using ghostnote::app::VelocityStalk;
using ghostnote::app::testing::putSymbol;
using ghostnote::app::testing::SongToEdit;
using ghostnote::audio::PlayedNote;
using ghostnote::audio::Sequence;
using ghostnote::core::Accent;
using ghostnote::core::Beat;
using ghostnote::core::Caret;
using ghostnote::core::Clef;
using ghostnote::core::Duration;
using ghostnote::core::Dynamic;
using ghostnote::core::Entry;
using ghostnote::core::Finger;
using ghostnote::core::Fraction;
using ghostnote::core::FretPosition;
using ghostnote::core::Harmonic;
using ghostnote::core::HarmonicKind;
using ghostnote::core::Instrument;
using ghostnote::core::InstrumentKind;
using ghostnote::core::KeyMode;
using ghostnote::core::KeySignature;
using ghostnote::core::MixChange;
using ghostnote::core::MixParameter;
using ghostnote::core::Note;
using ghostnote::core::NoteTiming;
using ghostnote::core::NoteValue;
using ghostnote::core::NoteVelocity;
using ghostnote::core::Pitch;
using ghostnote::core::RollNoteRef;
using ghostnote::core::RollPlace;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;
using ghostnote::core::Tuning;
using ghostnote::core::VelocityMode;
using ghostnote::core::Vibrato;
using ghostnote::core::Voice;

static_assert(sizeof(PlayedNote) == 64);

bool sendMousePress(QQuickItem& item, const QPointF& pos, Qt::MouseButton button) {
    QMouseEvent event(QEvent::MouseButtonPress, pos, pos, button, button, Qt::NoModifier);
    return QCoreApplication::sendEvent(&item, &event);
}

bool sendMouseMove(QQuickItem& item, const QPointF& pos, Qt::MouseButton button) {
    QMouseEvent event(QEvent::MouseMove, pos, pos, Qt::NoButton, button, Qt::NoModifier);
    return QCoreApplication::sendEvent(&item, &event);
}

bool sendMouseRelease(QQuickItem& item, const QPointF& pos, Qt::MouseButton button) {
    QMouseEvent event(QEvent::MouseButtonRelease, pos, pos, button, Qt::NoButton, Qt::NoModifier);
    return QCoreApplication::sendEvent(&item, &event);
}

void paintItem(QQuickPaintedItem& item, int width, int height) {
    QImage surface(width, height, QImage::Format_ARGB32_Premultiplied);
    surface.fill(Qt::white);
    QPainter painter(&surface);
    item.paint(&painter);
}

Song multiMeasureTwoTrackSong() {
    Song song;
    Staff s0(Clef::Treble, Tuning::standardGuitar(), 0);
    Track t0("Guitar", Instrument{.name = "Guitar", .kind = InstrumentKind::Pitched}, {s0});
    Staff s1(Clef::Treble);
    Track t1("Piano", Instrument{.name = "Piano", .kind = InstrumentKind::Keyboard}, {s1});
    song.addTrack(std::move(t0));
    song.addTrack(std::move(t1));
    song.appendMeasures(8);

    for (std::size_t m = 0; m < 8; ++m) {
        Note gNote{.pitch = Pitch::fromMidi(60 + static_cast<int>(m))};
        gNote.effects.dynamic = Dynamic::MF;
        song.track(0).staff(0).measure(m).voices[0].beats = {
            Beat{.duration = Duration(NoteValue::Whole), .notes = {gNote}}};

        Note pNote{.pitch = Pitch::fromMidi(72 + static_cast<int>(m))};
        song.track(1).staff(0).measure(m).voices[0].beats = {
            Beat{.duration = Duration(NoteValue::Whole), .notes = {pNote}}};
    }
    song.setMixChanges(
        0,
        {MixChange{
             .measure = 0, .offset = Fraction{}, .parameter = MixParameter::Volume, .value = 0.7},
         MixChange{
             .measure = 3, .offset = Fraction{}, .parameter = MixParameter::Volume, .value = 0.4},
         MixChange{
             .measure = 7, .offset = Fraction{}, .parameter = MixParameter::Volume, .value = 0.9}});
    return song;
}

} // namespace

TEST_CASE("Piano roll roadmap: nothing held twice - shared song and sequence pointers",
          "[app][lower][piano_roll]") {
    SongToEdit loaded("band.gp");
    ScoreDocument& doc = loaded.score;
    REQUIRE(doc.sequence() != nullptr);
    REQUIRE(doc.sequenceSong() != nullptr);

    TimeAxis axis;
    axis.setSequence(doc.sequence(), doc.sequenceSong());
    axis.setWidth(640.0);

    CHECK(axis.sequence().get() == doc.sequence().get());
    CHECK(axis.song().get() == doc.sequenceSong().get());

    const std::optional<PlayedTime> played = axis.played(640.0);
    REQUIRE(played.has_value());
    CHECK(&played->sequence() == doc.sequence().get());
    CHECK(&played->song() == doc.sequenceSong().get());
}

TEST_CASE("Piano roll roadmap: single painted item per lane, time-culled, zero cursor repaints",
          "[app][lower][piano_roll]") {
    const Song song = multiMeasureTwoTrackSong();
    const Sequence seq(song);
    REQUIRE(seq.notes().size() == 16);
    REQUIRE(seq.measures().size() == 8);

    // Measure 3 window only: binary search excludes measures 0..2 and 4..7 for notes, ghosts,
    // velocity stalks, and mix points.
    const auto& pm3 = seq.measures()[3];
    const TimeWindow win{
        .start = pm3.start, .pixelsPerSecond = 200.0, .width = (pm3.end - pm3.start) * 150.0};
    const PlayedTime played(seq, song, win);
    const std::vector<PitchRow> rows =
        notesLaneRows(seq, song, 0, song.measureHeader(0).keySignature, false);
    const double viewH = static_cast<double>(rows.size()) * 14.0;
    const Caret caret{.track = 0, .staff = 0, .measure = 3, .voice = 0, .beat = 0, .string = 1};

    const NotesLaneGeometry notesGeom = notesLaneGeometry(played, 0, caret, std::nullopt, rows,
                                                          14.0, 0.0, viewH, maxNoteDuration(seq));
    REQUIRE(notesGeom.bars.size() == 2); // primary bar on track 0 + ghost bar on track 1
    for (const NoteBar& bar : notesGeom.bars) {
        CHECK(bar.measure == 3);
    }

    const DynamicsLaneGeometry dynGeom = dynamicsLaneGeometry(played, 0, caret, std::nullopt);
    REQUIRE(dynGeom.stalks.size() == 1);
    CHECK(dynGeom.stalks.front().measure == 3);

    const MixLaneGeometry mixGeom = mixLaneGeometry(played, 0, MixParameter::Volume, 80.0);
    REQUIRE(mixGeom.points.size() == 1);
    CHECK(mixGeom.points.front().measure == 3);

    // Item-level checks: zero child items per note/stalk/point and zero repaints on cursor ticks.
    SongToEdit loaded("band.gp");
    ScoreDocument& doc = loaded.score;

    QQuickWindow window;
    TimeAxis axis;
    axis.setSequence(doc.sequence(), doc.sequenceSong());
    axis.setWidth(600.0);
    axis.showWholeSong();

    NotesLaneView notesView(window.contentItem());
    notesView.setSize(QSizeF(600.0, 200.0));
    notesView.setTrackHues({QVariant::fromValue(QColor(0x17, 0x8f, 0x86))});
    notesView.setAxis(&axis);
    notesView.setDocument(&doc);
    notesView.setVisible(true);

    DynamicsLaneView dynamicsView(window.contentItem());
    dynamicsView.setSize(QSizeF(600.0, 90.0));
    dynamicsView.setAxis(&axis);
    dynamicsView.setDocument(&doc);
    dynamicsView.setVisible(true);

    MixLaneView mixView(window.contentItem());
    mixView.setSize(QSizeF(600.0, 90.0));
    mixView.setAxis(&axis);
    mixView.setDocument(&doc);
    mixView.setParameter(QStringLiteral("volume"));
    mixView.setVisible(true);

    paintItem(notesView, 600, 200);
    paintItem(dynamicsView, 600, 90);
    paintItem(mixView, 600, 90);

    CHECK(notesView.childItems().isEmpty());
    CHECK(dynamicsView.childItems().isEmpty());
    CHECK(mixView.childItems().isEmpty());
    REQUIRE(!notesView.bars().empty());
    REQUIRE(!dynamicsView.geometry().stalks.empty());

    const int notesPaintsBefore = NotesLaneView::paints();
    const int dynPaintsBefore = DynamicsLaneView::paints();
    const int mixPaintsBefore = MixLaneView::paints();

    axis.setFollowing(false);
    for (int step = 1; step <= 5; ++step) {
        axis.setPosition(0.15 * static_cast<double>(step));
        QCoreApplication::processEvents();
    }

    CHECK(NotesLaneView::paints() == notesPaintsBefore);
    CHECK(DynamicsLaneView::paints() == dynPaintsBefore);
    CHECK(MixLaneView::paints() == mixPaintsBefore);
}

TEST_CASE("Piano roll roadmap: drag commits one undo step and mix edits trigger no layout",
          "[app][lower][piano_roll]") {
    SongToEdit loaded("new");
    ScoreDocument& doc = loaded.score;
    doc.typeDigit(0);
    REQUIRE(loaded.laidOut());

    QQuickWindow window;
    TimeAxis axis;
    axis.setSequence(doc.sequence(), doc.sequenceSong());
    QObject::connect(&doc, &ScoreDocument::sequenceChanged, &axis,
                     [&] { axis.setSequence(doc.sequence(), doc.sequenceSong()); });
    axis.setWidth(700.0);
    axis.showWholeSong();

    // 1. NotesLaneView drag: zero mutations while moving, 1 undo step on release.
    NotesLaneView notesView(window.contentItem());
    notesView.setSize(QSizeF(700.0, 220.0));
    notesView.setTrackHues({QVariant::fromValue(QColor(0x17, 0x8f, 0x86))});
    notesView.setAxis(&axis);
    notesView.setDocument(&doc);
    notesView.centreOnCaret();
    notesView.setVisible(true);
    paintItem(notesView, 700, 220);

    REQUIRE(notesView.bars().size() == 1);
    const NoteBar origBar = notesView.bars().front();
    const double origY = (origBar.row + 0.5) * notesView.rowHeight() - notesView.scrollY();
    const QPointF noteStart(
        static_cast<double>(origBar.x) + static_cast<double>(origBar.width) * 0.4, origY);
    const QPointF noteDest = noteStart + QPointF(80.0, -notesView.rowHeight());

    const Song beforeNoteDrag = *doc.song();
    REQUIRE(sendMousePress(notesView, noteStart, Qt::LeftButton));
    REQUIRE(sendMouseMove(notesView, noteDest, Qt::LeftButton));
    CHECK(*doc.song() == beforeNoteDrag);
    REQUIRE(sendMouseRelease(notesView, noteDest, Qt::LeftButton));
    REQUIRE(loaded.laidOut());
    CHECK(*doc.song() != beforeNoteDrag);
    CHECK(doc.undoName() == ScoreDocument::tr("Move note"));
    doc.undo();
    REQUIRE(loaded.laidOut());
    CHECK(*doc.song() == beforeNoteDrag);

    // 2. DynamicsLaneView drag: zero mutations while moving, 1 undo step on release.
    DynamicsLaneView dynView(window.contentItem());
    dynView.setSize(QSizeF(700.0, 100.0));
    dynView.setAxis(&axis);
    dynView.setDocument(&doc);
    dynView.setVisible(true);
    paintItem(dynView, 700, 100);

    REQUIRE(dynView.geometry().stalks.size() == 1);
    const VelocityStalk stalk = dynView.geometry().stalks.front();
    const double top = kDynamicsMarkBand + 4.0;
    const double bottom = dynView.height() - 6.0;
    const QPointF stalkStart(static_cast<double>(stalk.x),
                             dynamicsVelocityY(stalk.velocity, top, bottom));
    const QPointF stalkDest(static_cast<double>(stalk.x), dynamicsVelocityY(115, top, bottom));

    const Song beforeDynDrag = *doc.song();
    REQUIRE(sendMousePress(dynView, stalkStart, Qt::LeftButton));
    REQUIRE(sendMouseMove(dynView, stalkDest, Qt::LeftButton));
    CHECK(dynView.dragging());
    CHECK(*doc.song() == beforeDynDrag);
    REQUIRE(sendMouseRelease(dynView, stalkDest, Qt::LeftButton));
    CHECK_FALSE(dynView.dragging());
    REQUIRE(loaded.laidOut());
    CHECK(doc.undoName() == ScoreDocument::tr("Change note velocity"));
    doc.undo();
    REQUIRE(loaded.laidOut());
    CHECK(*doc.song() == beforeDynDrag);

    // 3. MixLaneView drag: 1 undo step, 1 sequence, and ZERO layout work (ADR-0111).
    MixLaneView mixView(window.contentItem());
    mixView.setSize(QSizeF(700.0, 100.0));
    mixView.setAxis(&axis);
    mixView.setDocument(&doc);
    mixView.setParameter(QStringLiteral("volume"));
    mixView.setVisible(true);
    paintItem(mixView, 700, 100);

    const LaneWork layoutsBefore = doc.layoutWork();
    const LaneWork sequencesBefore = doc.sequenceWork();
    const Song beforeMix = *doc.song();

    REQUIRE(sendMousePress(mixView, QPointF(120.0, 40.0), Qt::LeftButton));
    REQUIRE(sendMouseMove(mixView, QPointF(220.0, 25.0), Qt::LeftButton));
    CHECK(*doc.song() == beforeMix);
    REQUIRE(sendMouseRelease(mixView, QPointF(220.0, 25.0), Qt::LeftButton));
    REQUIRE(loaded.laidOut());

    CHECK(doc.song()->track(0).mixChanges().size() == 1);
    CHECK(doc.layoutWork().asked == layoutsBefore.asked);
    CHECK(doc.sequenceWork().asked == sequencesBefore.asked + 1);
    doc.undo();
    REQUIRE(loaded.laidOut());
    CHECK(*doc.song() == beforeMix);
}

TEST_CASE("Piano roll roadmap: default notes keep PlayedNote overrides unset and zero-cost",
          "[app][lower][piano_roll]") {
    Song song;
    song.addTrack(
        Track("Piano", Instrument{.name = "Piano", .kind = InstrumentKind::Keyboard}, {Staff{}}));
    song.appendMeasures(1);
    song.track(0).staff(0).measure(0).voices[0].beats = {Beat{
        .duration = Duration(NoteValue::Quarter), .notes = {Note{.pitch = Pitch::fromMidi(60)}}}};

    const Sequence seq(song);
    REQUIRE(seq.notes().size() == 1);
    CHECK_FALSE(seq.notes().front().velocityOverride.isCustom());
    CHECK_FALSE(seq.notes().front().timingOverride.isCustom());
}

TEST_CASE("Piano roll roadmap: song-driven setup, string/fret choice, and preserved effects",
          "[app][lower][piano_roll]") {
    // 1. Key spelling, drum kit pieces, and capo/tuning placement come from the song.
    Song song;
    Staff fretted(Clef::Treble, Tuning::standardGuitar(), 2);
    song.addTrack(
        Track("Guitar", Instrument{.name = "Guitar", .kind = InstrumentKind::Pitched}, {fretted}));
    song.addTrack(Track("Drums", Instrument{.name = "Drums", .kind = InstrumentKind::Percussion},
                        {Staff{Clef::Percussion}}));
    song.appendMeasures(2);
    song.measureHeader(0).keySignature = KeySignature(2, KeyMode::Major); // D major
    song.measureHeader(1).keySignature = KeySignature(2, KeyMode::Major);

    const Sequence initialSeq(song);
    const std::vector<PitchRow> guitarRows =
        notesLaneRows(initialSeq, song, 0, song.measureHeader(0).keySignature, false);
    const auto fSharpRow = std::ranges::find(guitarRows, 66, &PitchRow::key);
    REQUIRE(fSharpRow != guitarRows.end());
    CHECK(fSharpRow->inKey);
    CHECK(fSharpRow->label == QStringLiteral("F\u266F4"));

    const std::vector<PitchRow> drumRows =
        notesLaneRows(initialSeq, song, 1, song.measureHeader(0).keySignature, false);
    REQUIRE(!drumRows.empty());
    CHECK(drumRows.front().drum);

    // Adding a note with capo 2 accounts for capo when choosing fret.
    const Entry added = ghostnote::core::addRollNote(
        song, RollPlace{.track = 0, .staff = 0, .measure = 0, .voice = 0, .offset = Fraction{}}, 66,
        Duration(NoteValue::Quarter));
    REQUIRE(added.command != nullptr);
    REQUIRE_FALSE(added.refused.has_value());
    added.command->apply(song);

    const Note& placed = song.track(0).staff(0).measure(0).voices[0].beats[0].notes[0];
    REQUIRE(placed.position.has_value());
    const int expectedFret =
        66 - song.track(0).staff(0).tuning()->openString(placed.position->string).midiNumber() - 2;
    CHECK(placed.position->fret == expectedFret);

    // 2. Moving, lengthening, and repitching preserve effects/velocity/timing, and undo restores.
    const Song baseline = song;
    {
        auto& note = song.track(0).staff(0).measure(0).voices[0].beats[0].notes[0];
        note.effects.vibrato = Vibrato::Wide;
        note.effects.palmMute = true;
        note.effects.fingering = Finger::Ring;
        note.effects.accent = Accent::Marcato;
        note.effects.harmonic = Harmonic{.kind = HarmonicKind::Artificial, .fretTenths = 120};
        note.effects.velocity = NoteVelocity{.mode = VelocityMode::Offset, .value = 14};
        note.effects.timing = NoteTiming{.startOffset = -40, .playedLength = 360};
    }
    const Song withEffects = song;
    const RollNoteRef ref{.track = 0, .staff = 0, .measure = 0, .voice = 0, .beat = 0, .note = 0};

    // Lengthen across barline into measure 1 -> ties created, attack preserves all effects.
    const Entry resized = ghostnote::core::resizeRollNote(song, ref, Fraction(5, 4));
    REQUIRE(resized.command != nullptr);
    REQUIRE_FALSE(resized.refused.has_value());
    resized.command->apply(song);

    const Note& resizedHead = song.track(0).staff(0).measure(0).voices[0].beats[0].notes[0];
    CHECK(resizedHead.effects.vibrato == Vibrato::Wide);
    CHECK(resizedHead.effects.palmMute);
    CHECK(resizedHead.effects.fingering == Finger::Ring);
    CHECK(resizedHead.effects.accent == Accent::Marcato);
    CHECK(resizedHead.effects.harmonic.kind == HarmonicKind::Artificial);
    CHECK(resizedHead.effects.velocity == NoteVelocity{.mode = VelocityMode::Offset, .value = 14});
    CHECK(resizedHead.effects.timing == NoteTiming{.startOffset = -40, .playedLength = 360});
    REQUIRE(!song.track(0).staff(0).measure(1).voices[0].beats.empty());
    CHECK(song.track(0).staff(0).measure(1).voices[0].beats[0].notes[0].effects.tiedFromPrevious);

    // Move and repitch: keeps finger-locked string and all effects, undo brings original back.
    const Entry moved = ghostnote::core::moveRollNote(song, ref, 0, Fraction(1, 4), 67);
    REQUIRE(moved.command != nullptr);
    REQUIRE_FALSE(moved.refused.has_value());
    moved.command->apply(song);

    const Voice& v0 = song.track(0).staff(0).measure(0).voices[0];
    REQUIRE(v0.beats.size() >= 2);
    CHECK(v0.beats[0].isRest()); // leading rest written
    const Note& movedNote = v0.beats[1].notes[0];
    CHECK(movedNote.pitch.midiNumber() == 67);
    CHECK(movedNote.effects.vibrato == Vibrato::Wide);
    CHECK(movedNote.effects.palmMute);
    CHECK(movedNote.effects.fingering == Finger::Ring);
    CHECK(movedNote.effects.accent == Accent::Marcato);
    CHECK(movedNote.effects.harmonic.kind == HarmonicKind::Artificial);
    CHECK(movedNote.effects.velocity == NoteVelocity{.mode = VelocityMode::Offset, .value = 14});
    CHECK(movedNote.effects.timing == NoteTiming{.startOffset = -40, .playedLength = 360});

    moved.command->revert(song);
    resized.command->revert(song);
    CHECK(song == withEffects);

    // Manual lane state round-trip preserves player visibility/height choices.
    LowerLanes lanes;
    lanes.show(QStringLiteral("volume"), true);
    lanes.resize(QStringLiteral("volume"), 112);
    const QString savedState = lanes.state();
    LowerLanes restored;
    restored.setState(savedState);
    CHECK(restored.isShown(QStringLiteral("volume")));
    CHECK(restored.height(QStringLiteral("volume")) == 112);
    (void)baseline;
}

TEST_CASE("Piano roll roadmap: opens on caret notes zoomed to range and takes all song context",
          "[app][lower][piano_roll]") {
    using ghostnote::app::notesLaneInitialView;
    using ghostnote::app::NotesLaneInitialView;
    using ghostnote::core::TimeSignature;

    Song song;
    // Track 0: guitar with custom tuning (Drop D) and capo 2, narrow range (D3..G3).
    Staff guitarStaff(Clef::Treble8vb, Tuning::preset("drop-d"), 2);
    song.addTrack(Track("Guitar", Instrument{.name = "Guitar", .kind = InstrumentKind::Fretted},
                        {guitarStaff}));
    // Track 1: keyboard with wide 3-octave range (C3..C6) and caret on E4 (64).
    song.addTrack(
        Track("Keys", Instrument{.name = "Keys", .kind = InstrumentKind::Keyboard}, {Staff{}}));
    // Track 2: percussion with 2 active kit pieces.
    song.addTrack(Track("Drums", Instrument{.name = "Drums", .kind = InstrumentKind::Percussion},
                        {Staff{Clef::Percussion}}));
    song.appendMeasures(2);
    song.measureHeader(0).keySignature = KeySignature(3, KeyMode::Major); // A major
    song.measureHeader(1).keySignature = KeySignature(3, KeyMode::Major);
    song.measureHeader(0).timeSignature = TimeSignature(6, 8);
    song.measureHeader(1).timeSignature = TimeSignature(6, 8);

    // Track 0 notes: MIDI 52..57 (6 semitones) with PP dynamic in force.
    {
        Note n0{.pitch = Pitch::fromMidi(52), .position = FretPosition{.string = 5, .fret = 5}};
        n0.effects.dynamic = Dynamic::PP;
        Note n1{.pitch = Pitch::fromMidi(57), .position = FretPosition{.string = 4, .fret = 5}};
        n1.effects.dynamic = Dynamic::PP;
        song.track(0).staff(0).measure(0).voices[0].beats = {
            Beat{.duration = Duration(NoteValue::Quarter, 1), .notes = {n0}},
            Beat{.duration = Duration(NoteValue::Quarter, 1), .notes = {n1}},
        };
    }
    // Track 1 notes: wide range C3 (48) .. C6 (84), caret on E4 (64).
    song.track(1).staff(0).measure(0).voices[0].beats = {
        Beat{.duration = Duration(NoteValue::Quarter, 1),
             .notes = {Note{.pitch = Pitch::fromMidi(48)}}},
        Beat{.duration = Duration(NoteValue::Quarter, 1),
             .notes = {Note{.pitch = Pitch::fromMidi(84)}}},
    };
    song.track(1).staff(0).measure(1).voices[0].beats = {
        Beat{.duration = Duration(NoteValue::Quarter, 1),
             .notes = {Note{.pitch = Pitch::fromMidi(64)}}},
    };
    // Track 2 drums: kick (36) and snare (38).
    song.track(2).staff(0).measure(0).voices[0].beats = {
        Beat{.duration = Duration(NoteValue::Quarter, 1),
             .notes = {Note{.pitch = Pitch::fromMidi(36)}}},
        Beat{.duration = Duration(NoteValue::Quarter, 1),
             .notes = {Note{.pitch = Pitch::fromMidi(38)}}},
    };

    const Sequence seq(song);
    constexpr double kViewH = 180.0;

    // 1. Narrow range zooms in above default 14px and keeps full range inside viewport.
    const std::vector<PitchRow> guitarRows =
        notesLaneRows(seq, song, 0, song.measureHeader(0).keySignature, false);
    const NotesLaneInitialView narrowView = notesLaneInitialView(guitarRows, kViewH, 52, seq, 0);
    CHECK(narrowView.rowHeight > 14.0);
    CHECK(narrowView.rowHeight <= 22.0);
    const auto rowOf = [&](const std::vector<PitchRow>& r, int key) {
        return static_cast<int>(std::ranges::find(r, key, &PitchRow::key) - r.begin());
    };
    const int gLowRow = rowOf(guitarRows, 57);
    const int gHighRow = rowOf(guitarRows, 52);
    CHECK(static_cast<double>(gLowRow) * narrowView.rowHeight >= narrowView.scrollY);
    CHECK(static_cast<double>(gHighRow + 1) * narrowView.rowHeight <= narrowView.scrollY + kViewH);

    // 2. Wide range zooms out to minimum readable rowHeight and centres on caret's focus note.
    const std::vector<PitchRow> keysRows =
        notesLaneRows(seq, song, 1, song.measureHeader(1).keySignature, false);
    const NotesLaneInitialView wideView = notesLaneInitialView(keysRows, kViewH, 64, seq, 1);
    CHECK(wideView.rowHeight == 8.0);
    const int caretRow = rowOf(keysRows, 64);
    const double caretCenterY =
        (static_cast<double>(caretRow) + 0.5) * wideView.rowHeight - wideView.scrollY;
    CHECK(caretCenterY >= 0.0);
    CHECK(caretCenterY <= kViewH);
    CHECK(std::abs(caretCenterY - kViewH * 0.5) <= wideView.rowHeight);

    // 3. Drums: zooms to fit the whole kit, or the played pieces while it is folded to them.
    const std::vector<PitchRow> kitRows =
        notesLaneRows(seq, song, 2, song.measureHeader(0).keySignature, false);
    REQUIRE(kitRows.size() == 12);
    const NotesLaneInitialView kitView = notesLaneInitialView(kitRows, kViewH, 36, seq, 2);
    CHECK(12.0 * kitView.rowHeight <= kViewH);
    CHECK(kitView.rowHeight > 12.0);
    CHECK(kitView.scrollY == 0.0);
    const std::vector<PitchRow> drumRows =
        notesLaneRows(seq, song, 2, song.measureHeader(0).keySignature, true);
    REQUIRE(drumRows.size() == 2);
    const NotesLaneInitialView drumView = notesLaneInitialView(drumRows, kViewH, 36, seq, 2);
    CHECK(drumView.rowHeight == 22.0);
    CHECK(drumView.scrollY == 0.0);

    // 4. End-to-end in NotesLaneView + ScoreDocument: opening applies range zoom, takes time
    // signature / key / dynamic / tuning+capo, and closing+reopening re-centres on moved caret.
    SongToEdit loaded("new");
    ScoreDocument& doc = loaded.score;
    doc.setMeasureCount(2);
    doc.setTimeSignatureFrom(0, 6, 8);
    doc.setKeySignatureFrom(0, 3, false);
    REQUIRE(doc.setTrackTuning(0, QStringLiteral("D2 A2 D3 G3 B3 E4"), 2, false) >= 0);
    REQUIRE(loaded.laidOut());
    // Add two notes 10 semitones apart (MIDI 57..67) inside 6/8 (length 3/4) so range fits.
    doc.addRollNoteAt(0, 0, 0, 0, 0, 1, 57);
    doc.addRollNoteAt(0, 0, 0, 0, 1, 4, 67);
    REQUIRE(loaded.laidOut());
    putSymbol(doc, "dynamic", "pp");
    REQUIRE(loaded.laidOut());
    // A new note added in the roll inherits the PP dynamic in force.
    doc.addRollNoteAt(0, 0, 0, 0, 1, 2, 64);
    REQUIRE(loaded.laidOut());
    {
        const Voice& v0 = doc.song()->track(0).staff(0).measure(0).voices[0];
        REQUIRE(v0.beats.size() >= 3);
        CHECK(v0.beats.back().notes[0].pitch.midiNumber() == 64);
        CHECK(v0.beats.back().notes[0].effects.dynamic == Dynamic::PP);
    }

    QQuickWindow window;
    TimeAxis axis;
    axis.setSequence(doc.sequence(), doc.sequenceSong());
    QObject::connect(&doc, &ScoreDocument::sequenceChanged, &axis,
                     [&] { axis.setSequence(doc.sequence(), doc.sequenceSong()); });
    axis.setWidth(640.0);
    axis.showWholeSong();

    NotesLaneView notesView(window.contentItem());
    notesView.setSize(QSizeF(640.0, 180.0));
    notesView.setTrackHues({QVariant::fromValue(QColor(0x17, 0x8f, 0x86))});
    notesView.setAxis(&axis);
    notesView.setDocument(&doc);
    notesView.setVisible(true);
    paintItem(notesView, 640, 180);

    // 11-row span (+2 pad = 13) in 180px -> ~13.85px, distinct from hardcoded 14px, both endpoints
    // visible.
    CHECK(notesView.rowHeight() < 14.0);
    CHECK(notesView.rowHeight() >= 8.0);
    const auto viewRowOf = [&](int key) {
        return static_cast<int>(std::ranges::find(notesView.rows(), key, &PitchRow::key) -
                                notesView.rows().begin());
    };
    CHECK(static_cast<double>(viewRowOf(67)) * notesView.rowHeight() >= notesView.scrollY());
    CHECK(static_cast<double>(viewRowOf(57) + 1) * notesView.rowHeight() <=
          notesView.scrollY() + notesView.height());

    // Closing, adding a high note in measure 1, and reopening centres & zooms to new range.
    notesView.setVisible(false);
    doc.addRollNoteAt(0, 0, 1, 0, 0, 1, 81);
    REQUIRE(loaded.laidOut());
    notesView.setVisible(true);
    paintItem(notesView, 640, 180);
    CHECK(notesView.rowHeight() == 8.0);
    const int highCaretRow = viewRowOf(81);
    const double highCaretY =
        (static_cast<double>(highCaretRow) + 0.5) * notesView.rowHeight() - notesView.scrollY();
    CHECK(highCaretY >= 0.0);
    CHECK(highCaretY <= notesView.height());
}

TEST_CASE("Piano roll roadmap: nothing lost - whole beat, harmonic refusal message, and undo",
          "[app][lower][piano_roll]") {
    using ghostnote::core::PickStroke;
    using ghostnote::core::Strum;

    SongToEdit loaded("new");
    ScoreDocument& doc = loaded.score;
    doc.setMeasureCount(2);
    REQUIRE(loaded.laidOut());

    // 1. Moving a whole chord beat (all notes selected) preserves strum, whammy bar, text, lyrics,
    //    and note techniques, and undo brings the original song back.
    doc.addRollNoteAt(0, 0, 0, 0, 0, 1, 64); // string 1 open E4
    doc.addRollNoteAt(0, 0, 0, 0, 0, 1, 59); // string 2 open B3
    REQUIRE(loaded.laidOut());
    putSymbol(doc, "strum", "down");
    putSymbol(doc, "whammy", "dip", 300);
    putSymbol(doc, "pick-stroke", "down");
    loaded.editor.setBeatText(QStringLiteral("Chorus"));
    loaded.editor.setVerse(0, 0, QStringLiteral("go_"));
    loaded.editor.setChordSymbol(QStringLiteral("Em"));
    putSymbol(doc, "grace", "before");
    // The strings are open, where the catalogue puts no finger: a file may.
    const std::array finger{Finger::Middle};
    doc.enter(ghostnote::core::setFingering(*doc.editedSong(), doc.caret(), finger));
    putSymbol(doc, "accent");
    REQUIRE(loaded.laidOut());
    const Song beforeChordMove = *doc.song();
    doc.selectRollNote(0, 0, 0, 0, 0, 0, false, false);
    doc.selectRollNote(0, 0, 0, 0, 0, 1, false, true);
    REQUIRE(doc.rollSelectionCount() == 2);

    doc.moveRollNote(0, 0, 0, 0, 0, 0, 0, 1, 4, 64);
    REQUIRE(loaded.laidOut());
    {
        const Voice& v0 = doc.song()->track(0).staff(0).measure(0).voices[0];
        REQUIRE(v0.beats.size() >= 2);
        CHECK(v0.beats[0].isRest());
        CHECK(v0.beats[0].effects.strum == Strum::None);
        CHECK(v0.beats[0].effects.whammyBar.isEmpty());
        CHECK_FALSE(v0.beats[0].text);
        CHECK_FALSE(v0.beats[0].lyrics);

        const Beat& moved = v0.beats[1];
        CHECK(moved.notes.size() == 2);
        CHECK(moved.effects.strum == Strum::Down);
        CHECK_FALSE(moved.effects.whammyBar.isEmpty());
        CHECK(moved.effects.pickStroke == PickStroke::Down);
        REQUIRE(moved.text);
        CHECK(*moved.text == "Chorus");
        REQUIRE(moved.lyrics);
        CHECK((*moved.lyrics)[0].text == "go");
        CHECK((*moved.lyrics)[0].extend);
        REQUIRE(moved.chord);
        CHECK(moved.chord->name == "Em");
        CHECK(moved.graces.size() == 1);
        const Note& movedB3 = moved.notes[1]; // string 2 (B3) had caret when fingering/accent set
        CHECK(movedB3.effects.fingering == Finger::Middle);
        CHECK(movedB3.effects.accent == Accent::Accent);
    }
    doc.undo();
    REQUIRE(loaded.laidOut());
    CHECK(*doc.song() == beforeChordMove);

    // 2. Natural harmonic moved to a fret without one is reported via editFailed rather than
    //    silently dropped, leaves the harmonic intact, and undo stays clean.
    SongToEdit harmLoaded("new");
    ScoreDocument& harmDoc = harmLoaded.score;
    // Place D4 (62) on string 4 (D3 = 50, fret 12) and apply natural harmonic.
    harmDoc.addRollNoteAt(0, 0, 0, 0, 0, 1, 62);
    REQUIRE(harmLoaded.laidOut());
    while (
        harmDoc.song()->track(0).staff(0).measure(0).voices[0].beats[0].notes[0].position->string <
        4) {
        harmDoc.shiftRollString(false);
        REQUIRE(harmLoaded.laidOut());
    }
    REQUIRE(harmDoc.song()->track(0).staff(0).measure(0).voices[0].beats[0].notes[0].position ==
            FretPosition{.string = 4, .fret = 12});
    putSymbol(harmDoc, "harmonic", "natural");
    REQUIRE(harmLoaded.laidOut());

    QString lastFailure;
    int failures = 0;
    QObject::connect(&harmDoc, &ScoreDocument::editFailed, &harmDoc, [&](const QString& msg) {
        ++failures;
        lastFailure = msg;
    });

    const Song beforeRefusedHarmonic = *harmDoc.song();
    // Fret 6 (G#3 = 56) has no natural harmonic node -> refused with spoken message, nothing
    // dropped.
    harmDoc.moveRollNote(0, 0, 0, 0, 0, 0, 0, 1, 4, 56);
    CHECK(failures == 1);
    CHECK(lastFailure ==
          ScoreDocument::tr("No natural harmonic at this fret. Try fret 5, 7 or 12."));
    CHECK(*harmDoc.song() == beforeRefusedHarmonic);

    // Transposing selected natural harmonic onto fret 11 (C#4 = 61) also reports instead of
    // dropping.
    harmDoc.selectRollNote(0, 0, 0, 0, 0, 0, false, false);
    harmDoc.transposeSelection(-1);
    CHECK(failures == 2);
    CHECK(lastFailure ==
          ScoreDocument::tr("No natural harmonic at this fret. Try fret 5, 7 or 12."));
    CHECK(*harmDoc.song() == beforeRefusedHarmonic);

    // Moving to fret 7 (A3 = 57, a valid natural harmonic node) succeeds and updates fretTenths,
    // and undo restores fret 12 cleanly.
    harmDoc.moveRollNote(0, 0, 0, 0, 0, 0, 0, 1, 4, 57);
    REQUIRE(harmLoaded.laidOut());
    {
        const Voice& v0 = harmDoc.song()->track(0).staff(0).measure(0).voices[0];
        REQUIRE(v0.beats.size() >= 2);
        const Note& moved = v0.beats[1].notes[0];
        CHECK(moved.position == ghostnote::core::FretPosition{.string = 4, .fret = 7});
        CHECK(moved.effects.harmonic == Harmonic{.kind = HarmonicKind::Natural, .fretTenths = 70});
    }
    harmDoc.undo();
    REQUIRE(harmLoaded.laidOut());
    CHECK(*harmDoc.song() == beforeRefusedHarmonic);
}
