// SPDX-License-Identifier: AGPL-3.0-or-later
// Pure row model, geometry, hit-testing, ScoreDocument sync, and painted
// item tests for the piano roll notes lane.
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/clipboard.hpp>
#include <ghostnote/core/duration.hpp>
#include <ghostnote/core/edit_session.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/core/piano_roll.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/signature.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>

#include "dynamics_lane.hpp"
#include "lower_panel.hpp"
#include "notes_lane.hpp"
#include "notes_lane_item.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include "symbols_on.hpp"
#include <QColor>
#include <QCoreApplication>
#include <QCursor>
#include <QEvent>
#include <QHoverEvent>
#include <QImage>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPoint>
#include <QPointF>
#include <QQuickWindow>
#include <QRectF>
#include <QSizeF>
#include <QString>
#include <QVariantList>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace {

using Catch::Approx;
using ghostnote::app::CaretEditor;
using ghostnote::app::hitNoteBar;
using ghostnote::app::hitNoteBarZone;
using ghostnote::app::LegatoJoin;
using ghostnote::app::maxNoteDuration;
using ghostnote::app::NoteBar;
using ghostnote::app::NoteBarHitZone;
using ghostnote::app::notesLaneCellAt;
using ghostnote::app::NotesLaneDrag;
using ghostnote::app::NotesLaneDragKind;
using ghostnote::app::NotesLaneGeometry;
using ghostnote::app::notesLaneGeometry;
using ghostnote::app::notesLaneInitialScrollY;
using ghostnote::app::notesLaneNavigate;
using ghostnote::app::notesLaneOrderedNotes;
using ghostnote::app::notesLaneRows;
using ghostnote::app::notesLaneSnapStep;
using ghostnote::app::NotesLaneView;
using ghostnote::app::PitchHeaderView;
using ghostnote::app::PitchRow;
using ghostnote::app::PlayedTime;
using ghostnote::app::ScoreDocument;
using ghostnote::app::TimeAxis;
using ghostnote::app::TimeWindow;
using ghostnote::app::testing::putSymbol;
using ghostnote::app::testing::SongToEdit;
using ghostnote::audio::Sequence;
using ghostnote::core::Beat;
using ghostnote::core::BendCurve;
using ghostnote::core::BendForm;
using ghostnote::core::BendPoint;
using ghostnote::core::Caret;
using ghostnote::core::Clef;
using ghostnote::core::Duration;
using ghostnote::core::Harmonic;
using ghostnote::core::HarmonicKind;
using ghostnote::core::Instrument;
using ghostnote::core::InstrumentKind;
using ghostnote::core::KeyMode;
using ghostnote::core::KeySignature;
using ghostnote::core::Note;
using ghostnote::core::NoteEffect;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::SlideIn;
using ghostnote::core::SlideOut;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::TimeSignature;
using ghostnote::core::Track;
using ghostnote::core::Trill;
using ghostnote::core::Tuning;
using ghostnote::core::Tuplet;
using ghostnote::core::Vibrato;
using ghostnote::core::whammyCurve;

Note pitchedNote(int key, bool tied = false) {
    Note n{.pitch = Pitch::fromMidi(key)};
    n.effects.tiedFromPrevious = tied;
    return n;
}

Beat makeBeat(NoteValue value, std::vector<Note> notes = {}) {
    return Beat{.duration = Duration(value), .notes = std::move(notes)};
}

std::optional<PitchRow> findRowByKey(const std::vector<PitchRow>& rows, int key) {
    const auto it = std::ranges::find(rows, key, &PitchRow::key);
    if (it == rows.end()) {
        return std::nullopt;
    }
    return *it;
}

bool hasInk(const QImage& image, QRgb background) {
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            if (image.pixel(x, y) != background) {
                return true;
            }
        }
    }
    return false;
}

bool sendLeftClick(QQuickItem& item, const QPointF& pos) {
    QMouseEvent press(QEvent::MouseButtonPress, pos, pos, Qt::LeftButton, Qt::LeftButton,
                      Qt::NoModifier);
    const bool accepted = QCoreApplication::sendEvent(&item, &press);
    QMouseEvent release(QEvent::MouseButtonRelease, pos, pos, Qt::LeftButton, Qt::NoButton,
                        Qt::NoModifier);
    QCoreApplication::sendEvent(&item, &release);
    return accepted;
}

} // namespace

TEST_CASE("Notes lane rows: key spelling, unfolded/folded pitched, and drum kit", "[app][lower]") {
    SECTION("unfolded pitched track covers 21..108, expands for extreme notes, never hides "
            "out-of-key") {
        Song song;
        song.addTrack(Track("Piano", Instrument{.name = "Piano", .kind = InstrumentKind::Keyboard},
                            {Staff{}}));
        song.addTrack(Track("Drums",
                            Instrument{.name = "Drums", .kind = InstrumentKind::Percussion},
                            {Staff(Clef::Percussion)}));
        song.appendMeasures(1);
        // Play MIDI 18 (below A0) and 112 (above C8) on pitched track 0, and MIDI 120 on drums.
        song.track(0).staff(0).measure(0).voices[0].beats = {
            makeBeat(NoteValue::Quarter, {pitchedNote(18)}),
            makeBeat(NoteValue::Quarter, {pitchedNote(112)}),
        };
        song.track(1).staff(0).measure(0).voices[0].beats = {
            makeBeat(NoteValue::Quarter, {pitchedNote(120)}),
        };
        const Sequence seq(song);

        const std::vector<PitchRow> rowsC =
            notesLaneRows(seq, song, 0, KeySignature(0, KeyMode::Major), false);
        REQUIRE(rowsC.size() == 112 - 18 + 1); // drum MIDI 120 must NOT expand pitched range
        CHECK(rowsC.front().key == 112);
        CHECK(rowsC.back().key == 18);

        const auto c4 = findRowByKey(rowsC, 60);
        REQUIRE(c4.has_value());
        CHECK(c4->label == QStringLiteral("C4"));
        CHECK(c4->inKey);
        CHECK_FALSE(c4->blackKey);
        CHECK_FALSE(c4->drum);

        const auto cs4 = findRowByKey(rowsC, 61);
        REQUIRE(cs4.has_value());
        CHECK(cs4->label == QStringLiteral("C\u266F4"));
        CHECK_FALSE(cs4->inKey);
        CHECK(cs4->blackKey);

        // D major: F#4 (66) and C#4 (61) are in-key; F4 (65) is out-of-key.
        const std::vector<PitchRow> rowsD =
            notesLaneRows(seq, song, 0, KeySignature(2, KeyMode::Major), false);
        const auto fs4D = findRowByKey(rowsD, 66);
        REQUIRE(fs4D.has_value());
        CHECK(fs4D->label == QStringLiteral("F\u266F4"));
        CHECK(fs4D->inKey);
        const auto f4D = findRowByKey(rowsD, 65);
        REQUIRE(f4D.has_value());
        CHECK(f4D->label == QStringLiteral("F4"));
        CHECK_FALSE(f4D->inKey);

        // F major: Bb3 (58) is in-key; Gb4 (66) uses flats.
        const std::vector<PitchRow> rowsF =
            notesLaneRows(seq, song, 0, KeySignature(-1, KeyMode::Major), false);
        const auto bb3F = findRowByKey(rowsF, 58);
        REQUIRE(bb3F.has_value());
        CHECK(bb3F->label == QStringLiteral("B\u266D3"));
        CHECK(bb3F->inKey);
        const auto gb4F = findRowByKey(rowsF, 66);
        REQUIRE(gb4F.has_value());
        CHECK(gb4F->label == QStringLiteral("G\u266D4"));
        CHECK_FALSE(gb4F->inKey);

        // A minor: raised leading tone G#4 (68) is spelled with sharp, out of signature.
        const std::vector<PitchRow> rowsAm =
            notesLaneRows(seq, song, 0, KeySignature(0, KeyMode::Minor), false);
        const auto gs4Am = findRowByKey(rowsAm, 68);
        REQUIRE(gs4Am.has_value());
        CHECK(gs4Am->label == QStringLiteral("G\u266F4"));
        CHECK_FALSE(gs4Am->inKey);
        const auto a4Am = findRowByKey(rowsAm, 69);
        REQUIRE(a4Am.has_value());
        CHECK(a4Am->label == QStringLiteral("A4"));
        CHECK(a4Am->inKey);
    }

    SECTION("folded pitched track keeps only played keys, or C4..C5 when empty") {
        Song song;
        song.addTrack(Track("Piano", Instrument{.name = "Piano", .kind = InstrumentKind::Keyboard},
                            {Staff{}}));
        song.appendMeasures(1);
        const Sequence emptySeq(song);
        const std::vector<PitchRow> emptyFolded =
            notesLaneRows(emptySeq, song, 0, KeySignature{}, true);
        REQUIRE(emptyFolded.size() == 13);
        CHECK(emptyFolded.front().key == 72);
        CHECK(emptyFolded.back().key == 60);

        song.track(0).staff(0).measure(0).voices[0].beats = {
            makeBeat(NoteValue::Quarter, {pitchedNote(60), pitchedNote(64)}),
            makeBeat(NoteValue::Quarter, {pitchedNote(67)}),
            makeBeat(NoteValue::Quarter, {pitchedNote(64)}),
        };
        const Sequence seq(song);
        const std::vector<PitchRow> folded = notesLaneRows(seq, song, 0, KeySignature{}, true);
        REQUIRE(folded.size() == 3);
        CHECK(folded[0].key == 67);
        CHECK(folded[1].key == 64);
        CHECK(folded[2].key == 60);
    }

    SECTION("percussion track shows its full kit, and folds away the pieces not in use") {
        Song song;
        song.addTrack(Track("Drums",
                            Instrument{.name = "Drums", .kind = InstrumentKind::Percussion},
                            {Staff(Clef::Percussion)}));
        song.appendMeasures(1);

        const Sequence emptySeq(song);
        const std::vector<PitchRow> emptyDrums =
            notesLaneRows(emptySeq, song, 0, KeySignature{}, false);
        REQUIRE(emptyDrums.size() == ghostnote::core::drumPieces().size());
        CHECK(emptyDrums.front().key == 49); // Crash cymbal at top
        CHECK(emptyDrums.front().drum);

        // Play Bass drum (36), Snare (38), and non-kit Crash 2 (57).
        song.track(0).staff(0).measure(0).voices[0].beats = {
            makeBeat(NoteValue::Quarter, {pitchedNote(36), pitchedNote(38)}),
            makeBeat(NoteValue::Quarter, {pitchedNote(57)}),
        };
        const Sequence playedSeq(song);
        const std::vector<PitchRow> whole =
            notesLaneRows(playedSeq, song, 0, KeySignature{}, false);
        REQUIRE(whole.size() == ghostnote::core::drumPieces().size() + 1);
        CHECK(whole.back().key == 57); // Non-kit key appended
        const std::vector<PitchRow> activeDrums =
            notesLaneRows(playedSeq, song, 0, KeySignature{}, true);
        REQUIRE(activeDrums.size() == 3);
        CHECK(activeDrums[0].key == 38); // Snare precedes Bass drum in drumPieces() order
        CHECK(activeDrums[1].key == 36);
        CHECK(activeDrums[2].key == 57); // Non-kit key appended
        CHECK(activeDrums[2].drum);
    }

    SECTION("initial scroll centres on focusKey, else median played pitch, else middle C") {
        Song song;
        song.addTrack(Track("Piano", Instrument{.name = "Piano", .kind = InstrumentKind::Keyboard},
                            {Staff{}}));
        song.appendMeasures(1);
        const Sequence emptySeq(song);
        const std::vector<PitchRow> rows = notesLaneRows(emptySeq, song, 0, KeySignature{}, false);
        constexpr double kRowH = 14.0;
        constexpr double kViewH = 140.0; // 10 rows tall

        // Empty track -> centres on middle C (key 60, row index 108 - 60 = 48).
        const double emptyScroll =
            notesLaneInitialScrollY(rows, kRowH, kViewH, std::nullopt, emptySeq, 0);
        CHECK(emptyScroll == Approx(48.5 * kRowH - kViewH * 0.5));

        // Explicit focusKey (key 84, row 24) overrides played median.
        song.track(0).staff(0).measure(0).voices[0].beats = {
            makeBeat(NoteValue::Quarter, {pitchedNote(48)}),
            makeBeat(NoteValue::Quarter, {pitchedNote(50)}),
            makeBeat(NoteValue::Quarter, {pitchedNote(52)}),
        };
        const Sequence playedSeq(song);
        const double focused = notesLaneInitialScrollY(rows, kRowH, kViewH, 84, playedSeq, 0);
        CHECK(focused == Approx((108 - 84 + 0.5) * kRowH - kViewH * 0.5));

        // No focusKey -> median played pitch (key 50, row 58).
        const double medianScroll =
            notesLaneInitialScrollY(rows, kRowH, kViewH, std::nullopt, playedSeq, 0);
        CHECK(medianScroll == Approx((108 - 50 + 0.5) * kRowH - kViewH * 0.5));
    }
}

TEST_CASE("Notes lane geometry: ties, staccato/let-ring, frets, ghosts, culling, and hit-test",
          "[app][lower]") {
    SECTION("ties joined, staccato vs let-ring writtenWidth, and fretted string/fret") {
        Song song;
        song.addTrack(Track("Guitar", Instrument{.name = "Guitar", .kind = InstrumentKind::Fretted},
                            {Staff(Clef::Treble8vb, Tuning::preset("guitar"))}));
        song.appendMeasures(2);

        const Staff& staff = song.track(0).staff(0);
        // Measure 0 (0.0..2.0s at 120 BPM):
        // beat 0 (0.0..0.5s): tied to beat 1 (0.5..1.0s) -> 1 bar 1.0s long, writtenWidth == 0
        // beat 2 (1.0..1.5s): staccato -> played 0.25s, written 0.5s -> writtenWidth > width
        // beat 3 (1.5..2.0s): tied into measure 1 beat 0 (2.0..2.5s) -> 1 bar 1.0s long
        Note tieStart = staff.frettedNote(3, 5);
        Note tieEnd = staff.frettedNote(3, 5);
        tieEnd.effects.tiedFromPrevious = true;

        Note staccatoNote = staff.frettedNote(2, 3);
        staccatoNote.effects.staccato = true;

        Note crossTieStart = staff.frettedNote(1, 0);
        Note crossTieEnd = staff.frettedNote(1, 0);
        crossTieEnd.effects.tiedFromPrevious = true;

        song.track(0).staff(0).measure(0).voices[0].beats = {
            makeBeat(NoteValue::Quarter, {tieStart}),
            makeBeat(NoteValue::Quarter, {tieEnd}),
            makeBeat(NoteValue::Quarter, {staccatoNote}),
            makeBeat(NoteValue::Quarter, {crossTieStart}),
        };

        // Measure 1 (2.0..4.0s):
        // beat 0 (2.0..2.5s): tie continuation from measure 0
        // beat 1 (2.5..3.0s): letRing -> rings to end of measure (4.0s), written ends at 3.0s
        Note letRingNote = staff.frettedNote(4, 2);
        letRingNote.effects.letRing = true;
        song.track(0).staff(0).measure(1).voices[0].beats = {
            makeBeat(NoteValue::Quarter, {crossTieEnd}),
            makeBeat(NoteValue::Quarter, {letRingNote}),
            makeBeat(NoteValue::Half), // rest
        };

        const Sequence seq(song);
        const std::vector<PitchRow> rows = notesLaneRows(seq, song, 0, KeySignature{}, false);
        const double maxDur = maxNoteDuration(seq);
        CHECK(maxDur == Approx(1.5)); // letRing from 2.5s to 4.0s

        // Full window across [0.0, 4.0s] at 100 px/s.
        const TimeWindow fullWin{.start = 0.0, .pixelsPerSecond = 100.0, .width = 500.0};
        const Caret caret{.track = 0, .staff = 0, .measure = 0, .voice = 0, .beat = 2, .string = 2};
        const NotesLaneGeometry geom = notesLaneGeometry(
            PlayedTime(seq, song, fullWin), 0, caret, std::pair{std::size_t{0}, std::size_t{0}},
            rows, 14.0, 0.0, static_cast<double>(rows.size()) * 14.0, maxDur);
        const std::vector<NoteBar>& bars = geom.bars;

        REQUIRE(bars.size() == 4);
        // Bar 0: tied beat 0+1 (0..1s -> x=0, w=100, writtenX=0, writtenWidth=100, string 3 fret
        // 5, selected)
        CHECK(static_cast<double>(bars[0].x) == Approx(0.0));
        CHECK(static_cast<double>(bars[0].width) == Approx(100.0));
        CHECK(static_cast<double>(bars[0].writtenX) == Approx(0.0));
        CHECK(static_cast<double>(bars[0].writtenWidth) == Approx(100.0));
        CHECK_FALSE(bars[0].hasCustomTiming());
        CHECK(bars[0].string == 3);
        CHECK(bars[0].fret == 5);
        CHECK(bars[0].selected);
        CHECK_FALSE(bars[0].atCaret);

        // Bar 1: staccato beat 2 (1.0..1.25s -> x=100, w=25, writtenX=100, writtenWidth=50 > w,
        // atCaret)
        CHECK(static_cast<double>(bars[1].x) == Approx(100.0));
        CHECK(static_cast<double>(bars[1].width) == Approx(25.0));
        CHECK(static_cast<double>(bars[1].writtenX) == Approx(100.0));
        CHECK(static_cast<double>(bars[1].writtenWidth) == Approx(50.0));
        CHECK(bars[1].atCaret);
        CHECK(bars[1].selected);

        // Bar 2: cross-measure tie m0b3 -> m1b0 (1.5..2.5s -> x=150, w=100, writtenX=150,
        // writtenWidth=100)
        CHECK(static_cast<double>(bars[2].x) == Approx(150.0));
        CHECK(static_cast<double>(bars[2].width) == Approx(100.0));
        CHECK(static_cast<double>(bars[2].writtenX) == Approx(150.0));
        CHECK(static_cast<double>(bars[2].writtenWidth) == Approx(100.0));
        CHECK(bars[2].measure == 0);
        CHECK(bars[2].beat == 3);

        // Bar 3: letRing m1b1 (2.5..4.0s -> x=250, w=150, writtenX=250, writtenWidth=50 < w,
        // unselected)
        CHECK(static_cast<double>(bars[3].x) == Approx(250.0));
        CHECK(static_cast<double>(bars[3].width) == Approx(150.0));
        CHECK(static_cast<double>(bars[3].writtenX) == Approx(250.0));
        CHECK(static_cast<double>(bars[3].writtenWidth) == Approx(50.0));
        CHECK_FALSE(bars[3].selected);

        // Binary-search viewport starting at 2.2s catches cross-measure tie (started 1.5s, ends
        // 2.5s) and letRing (2.5..4.0s), excluding earlier notes.
        const TimeWindow clipWin{.start = 2.2, .pixelsPerSecond = 100.0, .width = 200.0};
        const NotesLaneGeometry clippedGeom =
            notesLaneGeometry(PlayedTime(seq, song, clipWin), 0, caret, std::nullopt, rows, 14.0,
                              0.0, static_cast<double>(rows.size()) * 14.0, maxDur);
        const std::vector<NoteBar>& clipped = clippedGeom.bars;
        REQUIRE(clipped.size() == 2);
        CHECK(clipped[0].measure == 0);
        CHECK(clipped[0].beat == 3);
        CHECK(clipped[1].measure == 1);
        CHECK(clipped[1].beat == 1);
    }

    SECTION("ghost tracks paint before caret track, skip cross-kind, and primary wins hit-test") {
        Song song;
        song.addTrack(
            Track("Lead", Instrument{.name = "Lead", .kind = InstrumentKind::Pitched}, {Staff{}}));
        song.addTrack(
            Track("Pad", Instrument{.name = "Pad", .kind = InstrumentKind::Keyboard}, {Staff{}}));
        song.addTrack(Track("Drums",
                            Instrument{.name = "Drums", .kind = InstrumentKind::Percussion},
                            {Staff(Clef::Percussion)}));
        song.appendMeasures(1);
        song.track(0).staff(0).measure(0).voices[0].beats = {
            makeBeat(NoteValue::Quarter, {pitchedNote(60)})};
        song.track(1).staff(0).measure(0).voices[0].beats = {
            makeBeat(NoteValue::Quarter, {pitchedNote(60)})};
        song.track(2).staff(0).measure(0).voices[0].beats = {
            makeBeat(NoteValue::Quarter, {pitchedNote(36)})};

        const Sequence seq(song);
        const std::vector<PitchRow> rows =
            notesLaneRows(seq, song, 0, KeySignature{}, true); // only C4 (60)
        REQUIRE(rows.size() == 1);
        const TimeWindow win{.start = 0.0, .pixelsPerSecond = 100.0, .width = 200.0};
        const NotesLaneGeometry geom =
            notesLaneGeometry(PlayedTime(seq, song, win), 0, Caret{}, std::nullopt, rows, 14.0, 0.0,
                              40.0, maxNoteDuration(seq));
        const std::vector<NoteBar>& bars = geom.bars;
        // Drum note excluded; Pad (ghost) placed before Lead (primary).
        REQUIRE(bars.size() == 2);
        CHECK(bars[0].ghost);
        CHECK(bars[0].track == 1);
        CHECK_FALSE(bars[1].ghost);
        CHECK(bars[1].track == 0);

        const auto hit = hitNoteBar(bars, 10.0, 5.0, 14.0, 0.0);
        REQUIRE(hit.has_value());
        CHECK(*hit == 1); // primary bar wins over ghost bar
        CHECK_FALSE(hitNoteBar(bars, 80.0, 5.0, 14.0, 0.0).has_value());
        CHECK_FALSE(hitNoteBar(bars, 10.0, 20.0, 14.0, 0.0).has_value());
    }
}

TEST_CASE("ScoreDocument caretToNote and caretKeyName sync", "[app][lower]") {
    SongToEdit loaded("band.gp");
    ScoreDocument& doc = loaded.score;
    REQUIRE(doc.song()->trackCount() >= 2);
    CHECK_FALSE(doc.caretKeyName().isEmpty());

    int caretChanges = 0;
    QObject::connect(&doc, &ScoreDocument::caretChanged, &doc, [&] { ++caretChanges; });
    doc.setKeySignatureFrom(0, 2, false);
    REQUIRE(loaded.laidOut());
    CHECK(caretChanges >= 1);
    CHECK(doc.caretKeyName() == QStringLiteral("D major"));

    caretChanges = 0;
    doc.undo();
    REQUIRE(loaded.laidOut());
    CHECK(caretChanges >= 1);
    CHECK(doc.caretKeyName() != QStringLiteral("D major"));

    // Move caret within same track (track 0) to measure 1.
    doc.setTrack(0);
    REQUIRE(loaded.laidOut());
    doc.caretToNote(0, 0, 1, 0, 0, 2);
    CHECK(doc.caretTrack() == 0);
    CHECK(doc.caretMeasure() == 1);
    CHECK(doc.caret().string == 2);

    // Clicking a ghost track note in single-track mode switches shown track and moves caret.
    doc.caretToNote(1, 0, 0, 0, 0, 1);
    REQUIRE(loaded.laidOut());
    CHECK(doc.track() == 1);
    CHECK(doc.caretTrack() == 1);
    CHECK(doc.caretMeasure() == 0);
    CHECK(doc.caretPage() >= 0);

    // Percussion track resolves valid 1-based drum lane when string <= 0.
    int drumTrack = -1;
    for (std::size_t t = 0; t < doc.song()->trackCount(); ++t) {
        if (doc.song()->track(t).instrument().kind == InstrumentKind::Percussion) {
            drumTrack = static_cast<int>(t);
            break;
        }
    }
    if (drumTrack >= 0) {
        doc.caretToNote(drumTrack, 0, 0, 0, 0, 0);
        REQUIRE(loaded.laidOut());
        CHECK(doc.caretTrack() == drumTrack);
        CHECK(doc.caret().string >= 1);
        CHECK(doc.caret().string <= static_cast<int>(ghostnote::core::drumPieces().size()));
    }
}

TEST_CASE("The caret goes to the lane of a drum's stroke, not to that of the key it sounds",
          "[app][lower]") {
    SongToEdit loaded("new");
    ScoreDocument& doc = loaded.score;
    doc.newSong(QStringLiteral("drum-kit"));
    REQUIRE(loaded.laidOut());
    // A half-open hat: written with the closed one, it sounds the open one's key.
    doc.moveCaret(ScoreDocument::CaretMove::StringDown);
    doc.typeDigit(2);
    REQUIRE(loaded.laidOut());
    const Note hat = doc.song()->track(0).staff(0).measure(0).voices[0].beats.front().notes.at(0);
    REQUIRE(ghostnote::core::drumLane(hat) == 2);
    REQUIRE(ghostnote::core::drumLaneOf(hat.pitch.midiNumber()) == 3);

    doc.moveCaret(ScoreDocument::CaretMove::StringDown);
    doc.caretToNote(0, 0, 0, 0, 0, 0);
    CHECK(doc.caret().string == 2);

    // The same from the roll of another kit, where it shows behind.
    doc.addTrack(QStringLiteral("drum-kit"));
    doc.setTrack(1);
    REQUIRE(loaded.laidOut());
    QQuickWindow window;
    TimeAxis axis;
    axis.setSequence(doc.sequence(), doc.sequenceSong());
    axis.setWidth(500.0);
    axis.showWholeSong();
    NotesLaneView lane(window.contentItem());
    lane.setSize(QSizeF(500.0, 800.0));
    lane.setAxis(&axis);
    lane.setDocument(&doc);
    QImage image(500, 800, QImage::Format_ARGB32_Premultiplied);
    {
        QPainter painter(&image);
        lane.paint(&painter);
    }
    REQUIRE(lane.bars().size() == 1);
    const NoteBar bar = lane.bars().front();
    REQUIRE(bar.ghost);
    const double y = (static_cast<double>(bar.row) + 0.5) * lane.rowHeight() - lane.scrollY();
    REQUIRE(sendLeftClick(lane, QPointF(static_cast<double>(bar.x) + 2.0, y)));
    CHECK(doc.caretTrack() == 0);
    CHECK(doc.caret().string == 2);
}

TEST_CASE("notes lane: the other tracks' notes are not drawn again for the pointer",
          "[app][lower]") {
    // Two guitars, no note of one over one of the other.
    SongToEdit loaded("new");
    ScoreDocument& doc = loaded.score;
    doc.addRollNoteAt(0, 0, 0, 0, 0, 1, 64);
    doc.addTrack(QStringLiteral("electric-guitar"));
    REQUIRE(loaded.laidOut());
    doc.addRollNoteAt(1, 0, 2, 0, 0, 1, 67);
    REQUIRE(loaded.laidOut());
    QQuickWindow window;
    TimeAxis axis;
    axis.setSequence(doc.sequence(), doc.sequenceSong());
    axis.setWidth(500.0);
    axis.showWholeSong();
    NotesLaneView lane(window.contentItem());
    lane.setSize(QSizeF(500.0, 400.0));
    lane.setAxis(&axis);
    lane.setDocument(&doc);
    lane.centreOnCaret();
    // As on a screen at 200 %.
    const auto painted = [&lane] {
        QImage image(1000, 800, QImage::Format_ARGB32_Premultiplied);
        image.setDevicePixelRatio(2.0);
        image.fill(Qt::white);
        QPainter painter(&image);
        lane.paint(&painter);
        painter.end();
        return image;
    };
    const auto pointAt = [&lane](QPointF at) {
        QHoverEvent move(QEvent::HoverMove, at, at, at);
        QCoreApplication::sendEvent(&lane, &move);
    };
    const QImage still = painted();
    const qint64 drawn = lane.othersDrawn();
    REQUIRE(drawn != 0);

    const auto middleOf = [&lane](const NoteBar& bar) {
        return QPointF(static_cast<double>(bar.x + bar.width / 2.0F),
                       (static_cast<double>(bar.row) + 0.5) * lane.rowHeight() - lane.scrollY());
    };
    const auto alone = [&](bool ghost) {
        return std::ranges::find_if(lane.bars(), [&](const NoteBar& bar) {
            const QPointF at = middleOf(bar);
            return bar.ghost == ghost && QRectF(5.0, 5.0, 490.0, 390.0).contains(at) &&
                   std::ranges::none_of(lane.bars(), [&](const NoteBar& other) {
                       return other.ghost != ghost && other.row == bar.row &&
                              other.x < bar.x + bar.width && bar.x < other.x + other.width;
                   });
        });
    };
    for (const bool ghost : {true, false}) {
        INFO("a note of " << (ghost ? "another track" : "this track"));
        const auto bar = alone(ghost);
        REQUIRE(bar != lane.bars().end());
        pointAt(middleOf(*bar));
        CHECK(painted() != still);
        CHECK(lane.othersDrawn() == drawn);
    }
    QHoverEvent leave(QEvent::HoverLeave, QPointF(-1.0, -1.0), QPointF(-1.0, -1.0), QPointF());
    QCoreApplication::sendEvent(&lane, &leave);
    CHECK(painted() == still);
    CHECK(lane.othersDrawn() == drawn);

    // Pointed at, it lies over itself, with rows that begin between two pixels
    // too: what it leaves plain is as the rest of the row.
    axis.zoomAround(8.0, 0.0);
    const double scrolled = lane.scrollY();
    lane.setScrollY(scrolled > 1.0 ? scrolled - 0.2 : scrolled + 0.2);
    REQUIRE(lane.scrollY() != scrolled);
    const QImage between = painted();
    const auto wide = alone(true);
    REQUIRE(wide != lane.bars().end());
    REQUIRE(wide->width > 12.0F);
    const QPointF centre = middleOf(*wide);
    pointAt(centre);
    const QImage over = painted();
    CHECK(over != between);
    // Away from the lines of the grid.
    const int inside = qRound(static_cast<double>(wide->x + wide->width * 0.4F) * 2.0);
    const int beside = qRound((static_cast<double>(wide->x + wide->width) + 3.0) * 2.0);
    const int top = qRound((centre.y() - lane.rowHeight() / 2.0) * 2.0);
    int plain = 0;
    for (int y = top; y < top + qRound(lane.rowHeight() * 2.0); ++y) {
        if (between.pixel(inside, y) == between.pixel(beside, y)) {
            ++plain;
            INFO("line " << y - top << " of the row");
            CHECK(over.pixel(inside, y) == over.pixel(beside, y));
        }
    }
    CHECK(plain > 0);
    QCoreApplication::sendEvent(&lane, &leave);

    // Where they stand, and only while they show.
    const auto other = alone(true);
    REQUIRE(other != lane.bars().end());
    const QPoint pixel = (middleOf(*other) * 2.0).toPoint();
    REQUIRE(lane.setProperty("showOthers", false));
    CHECK(painted().pixelColor(pixel) != between.pixelColor(pixel));
    CHECK(lane.othersDrawn() == 0);
    REQUIRE(lane.setProperty("showOthers", true));
    CHECK(painted() == between);
    const qint64 shown = lane.othersDrawn();
    lane.setTrackHues(QVariantList(2, QVariant::fromValue(QColor(Qt::red))));
    CHECK(painted().pixelColor(pixel) != between.pixelColor(pixel));
    CHECK(lane.othersDrawn() != shown);
}

TEST_CASE("NotesLaneView & PitchHeaderView: paint, zero cursor repaints, click, fold, scroll",
          "[app][lower]") {
    SongToEdit loaded("band.gp");
    ScoreDocument& doc = loaded.score;
    REQUIRE(doc.song()->trackCount() >= 2);

    QQuickWindow window;
    TimeAxis axis;
    axis.setSequence(doc.sequence(), doc.sequenceSong());
    QObject::connect(&doc, &ScoreDocument::sequenceChanged, &axis,
                     [&] { axis.setSequence(doc.sequence(), doc.sequenceSong()); });
    axis.setWidth(500.0);
    axis.showWholeSong();

    NotesLaneView lane(window.contentItem());
    lane.setSize(QSizeF(500.0, 180.0));
    lane.setTrackHues({QVariant::fromValue(QColor(0x17, 0x8f, 0x86)),
                       QVariant::fromValue(QColor(0xc2, 0x6a, 0x1a))});
    lane.setSurface(QColor(Qt::white));
    lane.setLineColour(QColor(Qt::gray));
    lane.setInk(QColor(Qt::black));
    lane.setAccent(QColor(0x6c, 0x4c, 0xf5));
    lane.setKeyShade(QColor(0x6c, 0x4c, 0xf5, 32));
    lane.setAxis(&axis);
    lane.setDocument(&doc);

    PitchHeaderView header(window.contentItem());
    header.setSize(QSizeF(112.0, 180.0));
    header.setSurface(QColor(Qt::white));
    header.setLineColour(QColor(Qt::gray));
    header.setInk(QColor(Qt::black));
    header.setInkSoft(QColor(Qt::darkGray));
    header.setKeyShade(QColor(0x6c, 0x4c, 0xf5, 32));
    header.setAccent(QColor(0x6c, 0x4c, 0xf5));
    header.setNotesLane(&lane);

    REQUIRE(!lane.rows().empty());
    const int paintsBefore = NotesLaneView::paints();
    const int headerPaintsBefore = PitchHeaderView::paints();

    QImage laneImg(500, 180, QImage::Format_ARGB32_Premultiplied);
    laneImg.fill(Qt::white);
    {
        QPainter painter(&laneImg);
        lane.paint(&painter);
    }
    CHECK(NotesLaneView::paints() == paintsBefore + 1);
    CHECK(hasInk(laneImg, QColor(Qt::white).rgb()));

    QImage headerImg(112, 180, QImage::Format_ARGB32_Premultiplied);
    headerImg.fill(Qt::white);
    {
        QPainter painter(&headerImg);
        header.paint(&painter);
    }
    CHECK(PitchHeaderView::paints() == headerPaintsBefore + 1);
    CHECK(hasInk(headerImg, QColor(Qt::white).rgb()));

    // Black keys extend from the left over the natural key bed, with a
    // separate light gutter towards the grid for pitch names.
    int accidentals = 0;
    for (std::size_t row = 0; row < lane.rows().size(); ++row) {
        const double center = (static_cast<double>(row) + 0.5) * lane.rowHeight() - lane.scrollY();
        if (center < 0 || center >= headerImg.height() || !lane.rows()[row].blackKey) {
            continue;
        }
        const int y = static_cast<int>(center);
        CHECK(headerImg.pixelColor(20, y).lightness() < 100);
        CHECK(headerImg.pixelColor(42, y - 2).lightness() > 150);
        ++accidentals;
    }
    CHECK(accidentals > 0);

    // Playback cursor ticks must NOT repaint NotesLaneView.
    int paintedCount = 0;
    QObject::connect(&lane, &NotesLaneView::painted, &lane, [&] { ++paintedCount; });
    axis.setPosition(0.3);
    axis.setPosition(0.7);
    QCoreApplication::processEvents();
    CHECK(paintedCount == 0);

    // scrollVerticalBy clamps and centreOnCaret restores centred position.
    const double initialScroll = lane.scrollY();
    lane.scrollVerticalBy(56.0);
    CHECK(lane.scrollY() >= 0.0);
    CHECK(lane.scrollY() <= lane.maxScrollY());
    if (lane.maxScrollY() > 56.0) {
        CHECK(lane.scrollY() != Approx(initialScroll));
    }
    lane.centreOnCaret();
    CHECK(lane.scrollY() == Approx(initialScroll));

    // Fold shrinks row count to distinct played pitches of caretTrack.
    const std::size_t unfoldedCount = lane.rows().size();
    lane.setFolded(true);
    CHECK(lane.rows().size() < unfoldedCount);

    // Unfold, refresh geometry by painting, and click a visible bar unconditionally.
    lane.setFolded(false);
    {
        QPainter painter(&laneImg);
        lane.paint(&painter);
    }
    REQUIRE(!lane.bars().empty());
    const auto primaryIt = std::ranges::find_if(lane.bars(), [&](const NoteBar& b) {
        const double cy = (static_cast<double>(b.row) + 0.5) * lane.rowHeight() - lane.scrollY();
        return !b.ghost && b.x >= 0.0f && static_cast<double>(b.x) + 2.0 < lane.width() &&
               cy >= 0.0 && cy < lane.height();
    });
    REQUIRE(primaryIt != lane.bars().end());
    {
        const NoteBar target = *primaryIt;
        const double clickX = static_cast<double>(target.x) + 2.0;
        const double clickY =
            (static_cast<double>(target.row) + 0.5) * lane.rowHeight() - lane.scrollY();
        REQUIRE(sendLeftClick(lane, QPointF(clickX, clickY)));
        CHECK(doc.caretMeasure() == static_cast<int>(target.measure));
    }

    // Ensure a ghost bar on track 1 switches track when clicked in folded mode.
    doc.setTrack(0);
    REQUIRE(loaded.laidOut());
    lane.setFolded(false);
    lane.scrollVerticalBy(-lane.scrollY()); // scan or keep centred; search full visible window
    {
        QPainter painter(&laneImg);
        lane.paint(&painter);
    }
    if (const auto ghostIt = std::ranges::find_if(
            lane.bars(),
            [&](const NoteBar& b) {
                const double cy =
                    (static_cast<double>(b.row) + 0.5) * lane.rowHeight() - lane.scrollY();
                return b.ghost && b.x >= 0.0f && static_cast<double>(b.x) + 2.0 < lane.width() &&
                       cy >= 0.0 && cy < lane.height();
            });
        ghostIt != lane.bars().end()) {
        const NoteBar ghostTarget = *ghostIt;
        const double clickX = static_cast<double>(ghostTarget.x) + 2.0;
        const double clickY =
            (static_cast<double>(ghostTarget.row) + 0.5) * lane.rowHeight() - lane.scrollY();
        REQUIRE(sendLeftClick(lane, QPointF(clickX, clickY)));
        REQUIRE(loaded.laidOut());
        CHECK(doc.caretTrack() == static_cast<int>(ghostTarget.track));
    }

    // Percussion track displays drum rows and paints cleanly.
    for (std::size_t t = 0; t < doc.song()->trackCount(); ++t) {
        if (doc.song()->track(t).instrument().kind == InstrumentKind::Percussion) {
            doc.setTrack(static_cast<int>(t));
            REQUIRE(loaded.laidOut());
            CHECK(lane.percussion());
            QPainter lanePainter(&laneImg);
            lane.paint(&lanePainter);
            QPainter hdrPainter(&headerImg);
            header.paint(&hdrPainter);
            break;
        }
    }

    // Hidden lane skips row/geometry rebuild until shown again.
    doc.setTrack(0);
    REQUIRE(loaded.laidOut());
    lane.setVisible(false);
    const std::size_t rowsWhileHidden = lane.rows().size();
    lane.setFolded(true);
    CHECK(lane.rows().size() == rowsWhileHidden);
    lane.setVisible(true);
    CHECK(lane.rows().size() < unfoldedCount);
}

TEST_CASE("Notes lane techniques: pitch lines, tremolo/trill, legato joins, and touch marks",
          "[app][lower]") {
    constexpr double kRowH = 14.0;
    const TimeWindow fullWin{.start = 0.0, .pixelsPerSecond = 100.0, .width = 1600.0};

    SECTION("bend, slides, vibrato, and whammy bar produce expected pitchPoints") {
        Song song;
        song.addTrack(Track("Guitar", Instrument{.name = "Guitar", .kind = InstrumentKind::Fretted},
                            {Staff(Clef::Treble8vb, Tuning::preset("guitar"))}));
        song.addTrack(Track("Ghost", Instrument{.name = "Ghost", .kind = InstrumentKind::Fretted},
                            {Staff(Clef::Treble8vb, Tuning::preset("guitar"))}));
        song.appendMeasures(2);
        const Staff& staff = song.track(0).staff(0);
        const Staff& ghostStaff = song.track(1).staff(0);

        // Measure 0 (0.0..2.0s, 0.5s per quarter):
        // beat 0: Bend +200 cents (rises 2 rows)
        Note bendNote = staff.frettedNote(3, 5);
        bendNote.effects.bend = BendCurve::bend(200);

        // beat 1: SlideIn::FromBelow + SlideOut::Shift -> next note on string 3 is fret 8 (+300c)
        Note shiftSlideNote = staff.frettedNote(3, 5);
        shiftSlideNote.effects.slideIn = SlideIn::FromBelow;
        shiftSlideNote.effects.slideOut = SlideOut::Shift;

        // beat 2: target of shift slide (fret 8), with Vibrato::Wide (+/- 50 cents)
        Note vibratoNote = staff.frettedNote(3, 8);
        vibratoNote.effects.vibrato = Vibrato::Wide;

        // beat 3: whammy bar dive (-400 cents -> drops 4 rows)
        Note whammyNote = staff.frettedNote(2, 5);
        Beat whammyBeat = makeBeat(NoteValue::Quarter, {whammyNote});
        whammyBeat.effects.whammyBar = whammyCurve(BendForm::BendRelease, -400);

        song.track(0).staff(0).measure(0).voices[0].beats = {
            makeBeat(NoteValue::Quarter, {bendNote}),
            makeBeat(NoteValue::Quarter, {shiftSlideNote}),
            makeBeat(NoteValue::Quarter, {vibratoNote}),
            whammyBeat,
        };

        // Measure 1 (2.0..4.0s):
        // beat 0: SlideOut::Legato from fret 5 -> beat 1 fret 7 (+200 cents, no new attack)
        Note legSlideStart = staff.frettedNote(4, 5);
        legSlideStart.effects.slideOut = SlideOut::Legato;
        Note legSlideEnd = staff.frettedNote(4, 7);
        // beat 2: letRing + bend (bend stays on written 0.5s span, not stretched over rest)
        Note letRingBend = staff.frettedNote(1, 3);
        letRingBend.effects.letRing = true;
        letRingBend.effects.bend = BendCurve::bend(100);
        song.track(0).staff(0).measure(1).voices[0].beats = {
            makeBeat(NoteValue::Quarter, {legSlideStart}),
            makeBeat(NoteValue::Quarter, {legSlideEnd}),
            makeBeat(NoteValue::Quarter, {letRingBend}),
            makeBeat(NoteValue::Quarter),
        };

        // Ghost track has a bend too — must skip technique computation!
        Note ghostBend = ghostStaff.frettedNote(3, 5);
        ghostBend.effects.bend = BendCurve::bend(200);
        ghostBend.effects.palmMute = true;
        song.track(1).staff(0).measure(0).voices[0].beats = {
            makeBeat(NoteValue::Quarter, {ghostBend}),
        };

        const Sequence seq(song);
        const std::vector<PitchRow> rows = notesLaneRows(seq, song, 0, KeySignature{}, false);
        const NotesLaneGeometry geom =
            notesLaneGeometry(PlayedTime(seq, song, fullWin), 0, Caret{}, std::nullopt, rows, kRowH,
                              0.0, static_cast<double>(rows.size()) * kRowH, maxNoteDuration(seq));

        // 1 ghost bar + 7 primary bars.
        REQUIRE(geom.bars.size() == 8);
        const NoteBar& ghostBar = geom.bars[0];
        CHECK(ghostBar.ghost);
        CHECK(ghostBar.pitchCount == 0);
        CHECK_FALSE(ghostBar.palmMute);

        auto pointSpan = [&](const NoteBar& bar) {
            return std::span<const QPointF>(geom.pitchPoints)
                .subspan(bar.pitchStart, bar.pitchCount);
        };

        // Bar 1 (primary 0): bend +200 cents -> rises by 2 * kRowH.
        const NoteBar& bendBar = geom.bars[1];
        REQUIRE(bendBar.pitchCount >= 3);
        const auto bendPts = pointSpan(bendBar);
        const double bendCenterY = (static_cast<double>(bendBar.row) + 0.5) * kRowH;
        CHECK(bendPts.front().y() == Approx(bendCenterY));
        CHECK(bendPts.back().y() == Approx(bendCenterY - 2.0 * kRowH));

        // Bar 2 (primary 1): SlideIn::FromBelow (-500c -> +5*kRowH) & SlideOut::Shift (+300c ->
        // -3*kRowH).
        const NoteBar& slideBar = geom.bars[2];
        REQUIRE(slideBar.pitchCount >= 4);
        const auto slidePts = pointSpan(slideBar);
        const double slideCenterY = (static_cast<double>(slideBar.row) + 0.5) * kRowH;
        CHECK(slidePts.front().y() == Approx(slideCenterY + 5.0 * kRowH));
        CHECK(slidePts.back().y() == Approx(slideCenterY - 3.0 * kRowH));

        // Bar 3 (primary 2): Vibrato::Wide (+/- 50 cents -> +/- 0.5 * kRowH).
        const NoteBar& vibBar = geom.bars[3];
        REQUIRE(vibBar.pitchCount >= 4);
        const auto vibPts = pointSpan(vibBar);
        const double vibCenterY = (static_cast<double>(vibBar.row) + 0.5) * kRowH;
        const auto [minIt, maxIt] =
            std::ranges::minmax_element(vibPts, {}, [](const QPointF& p) { return p.y(); });
        CHECK(minIt->y() == Approx(vibCenterY - 0.5 * kRowH));
        CHECK(maxIt->y() == Approx(vibCenterY + 0.5 * kRowH));

        // Bar 4 (primary 3): Whammy bar dive -400 cents -> drops +4 * kRowH then returns.
        const NoteBar& whammyBar = geom.bars[4];
        REQUIRE(whammyBar.pitchCount >= 3);
        const auto whammyPts = pointSpan(whammyBar);
        const double whammyCenterY = (static_cast<double>(whammyBar.row) + 0.5) * kRowH;
        const auto deepest =
            std::ranges::max_element(whammyPts, {}, [](const QPointF& p) { return p.y(); });
        CHECK(deepest->y() == Approx(whammyCenterY + 4.0 * kRowH));
        CHECK(whammyPts.back().y() == Approx(whammyCenterY));

        // Bar 5 -> Bar 6: Legato slide out (+200 cents) joins Bar 6 with legato == true.
        const NoteBar& legStart = geom.bars[5];
        const NoteBar& legEnd = geom.bars[6];
        REQUIRE(legStart.pitchCount >= 3);
        const auto legPts = pointSpan(legStart);
        const double legCenterY = (static_cast<double>(legStart.row) + 0.5) * kRowH;
        CHECK(legPts.back().y() == Approx(legCenterY - 2.0 * kRowH));
        CHECK(legEnd.legato);
        REQUIRE(geom.joins.size() == 1);
        CHECK(static_cast<double>(geom.joins[0].fromX) ==
              Approx(static_cast<double>(legStart.x + legStart.width)));
        CHECK(static_cast<double>(geom.joins[0].fromY) == Approx(legCenterY));
        CHECK(static_cast<double>(geom.joins[0].toX) == Approx(static_cast<double>(legEnd.x)));
        CHECK(static_cast<double>(geom.joins[0].toY) ==
              Approx((static_cast<double>(legEnd.row) + 0.5) * kRowH));

        // Bar 7 (primary 6): letRing + bend keeps pitch line over written 0.5s (50 px), not 1.0s!
        const NoteBar& ringBend = geom.bars[7];
        REQUIRE(ringBend.pitchCount >= 3);
        CHECK(ringBend.writtenWidth < ringBend.width);
        const auto ringPts = pointSpan(ringBend);
        CHECK(ringPts.back().x() ==
              Approx(static_cast<double>(ringBend.x + ringBend.writtenWidth)));

        // Non-zero scrollY must keep pitchPoints and joins in un-scrolled content coordinates.
        const NotesLaneGeometry scrolledGeom = notesLaneGeometry(
            PlayedTime(seq, song, fullWin), 0, Caret{}, std::nullopt, rows, kRowH, 10.0 * kRowH,
            static_cast<double>(rows.size()) * kRowH, maxNoteDuration(seq));
        for (const NoteBar& sb : scrolledGeom.bars) {
            if (sb.measure == bendBar.measure && sb.beat == bendBar.beat && !sb.ghost) {
                const auto scrolledPts = std::span<const QPointF>(scrolledGeom.pitchPoints)
                                             .subspan(sb.pitchStart, sb.pitchCount);
                REQUIRE(scrolledPts.size() == bendPts.size());
                CHECK(scrolledPts.front().y() == Approx(bendPts.front().y()));
                CHECK(scrolledPts.back().y() == Approx(bendPts.back().y()));
            }
        }
    }

    SECTION("tremolo picking, continuous bend across strokes, and trills") {
        Song song;
        song.addTrack(Track("Guitar", Instrument{.name = "Guitar", .kind = InstrumentKind::Fretted},
                            {Staff(Clef::Treble8vb, Tuning::preset("guitar"))}));
        song.appendMeasures(1);
        const Staff& staff = song.track(0).staff(0);

        // Beat 0 (quarter, 0..0.5s): 16th tremolo picking (4 strokes) + Bend(200)
        Note tremNote = staff.frettedNote(2, 5);
        tremNote.effects.bend = BendCurve::bend(200);
        Beat tremBeat = makeBeat(NoteValue::Quarter, {tremNote});
        tremBeat.effects.tremoloPicking = NoteValue::Sixteenth;

        // Beat 1 (quarter, 0.5..1.0s): 16th trill +2 semitones (4 alternating strokes)
        Note trillNote = staff.frettedNote(3, 5);
        trillNote.effects.trill = Trill{.semitones = 2, .speed = NoteValue::Sixteenth};
        Beat trillBeat = makeBeat(NoteValue::Quarter, {trillNote});

        song.track(0).staff(0).measure(0).voices[0].beats = {
            tremBeat,
            trillBeat,
            makeBeat(NoteValue::Half),
        };

        const Sequence seq(song);
        const std::vector<PitchRow> rows = notesLaneRows(seq, song, 0, KeySignature{}, false);
        const NotesLaneGeometry geom =
            notesLaneGeometry(PlayedTime(seq, song, fullWin), 0, Caret{}, std::nullopt, rows, kRowH,
                              0.0, static_cast<double>(rows.size()) * kRowH, maxNoteDuration(seq));

        REQUIRE(geom.bars.size() == 8);
        // Strokes 0..3: tremolo with firstStroke true only on stroke 0, continuous bend across all
        // 4!
        for (std::size_t i = 0; i < 4; ++i) {
            CHECK(geom.bars[i].tremolo);
            CHECK_FALSE(geom.bars[i].trill);
            CHECK(geom.bars[i].firstStroke == (i == 0));
            REQUIRE(geom.bars[i].pitchCount >= 2);
        }
        const double tremCenterY = (static_cast<double>(geom.bars[0].row) + 0.5) * kRowH;
        // Stroke 0 bends from 0 to 100 cents; stroke 1 continues seamlessly from 100 to 200 cents!
        const QPointF s0End =
            geom.pitchPoints[geom.bars[0].pitchStart + geom.bars[0].pitchCount - 1];
        const QPointF s1Start = geom.pitchPoints[geom.bars[1].pitchStart];
        const QPointF s1End =
            geom.pitchPoints[geom.bars[1].pitchStart + geom.bars[1].pitchCount - 1];
        CHECK(s0End.y() == Approx(tremCenterY - kRowH));
        CHECK(s1Start.y() == Approx(s0End.y()));
        CHECK(s1End.y() == Approx(tremCenterY - 2.0 * kRowH));

        // Strokes 4..7: trill alternating base key and base + 2 semitones, firstStroke only on 4.
        const int baseKey = geom.bars[4].key;
        for (std::size_t i = 4; i < 8; ++i) {
            CHECK(geom.bars[i].trill);
            CHECK_FALSE(geom.bars[i].tremolo);
            CHECK(geom.bars[i].firstStroke == (i == 4));
            const int expectedKey = ((i - 4) % 2 == 0) ? baseKey : baseKey + 2;
            CHECK(geom.bars[i].key == expectedKey);
        }
    }

    SECTION("the strokes of a tremolo that opens its measure, by a hand that comes early") {
        Song song;
        song.addTrack(Track("Guitar", Instrument{.name = "Guitar", .kind = InstrumentKind::Fretted},
                            {Staff(Clef::Treble8vb, Tuning::preset("guitar"))}));
        song.appendMeasures(16);
        song.track(0).setHumanTouch(true);
        Beat picked = makeBeat(NoteValue::Quarter, {song.track(0).staff(0).frettedNote(2, 5)});
        picked.effects.tremoloPicking = NoteValue::Sixteenth;
        for (std::size_t m = 0; m < 16; ++m) {
            song.track(0).staff(0).measure(m).voices[0].beats = {picked};
        }
        const Sequence seq(song);
        const TimeWindow all{.start = 0.0, .pixelsPerSecond = 40.0, .width = 1300.0};
        const std::vector<PitchRow> rows = notesLaneRows(seq, song, 0, KeySignature{}, false);
        const NotesLaneGeometry geom =
            notesLaneGeometry(PlayedTime(seq, song, all), 0, Caret{}, std::nullopt, rows, kRowH,
                              0.0, static_cast<double>(rows.size()) * kRowH, maxNoteDuration(seq));
        REQUIRE(geom.bars.size() == 64);
        CHECK(std::ranges::any_of(seq.notes(), [](const auto& note) {
            return note.start < 2.0 * static_cast<double>(note.pass);
        }));
        for (std::size_t i = 0; i < geom.bars.size(); ++i) {
            CHECK(geom.bars[i].firstStroke == (i % 4 == 0));
        }
    }

    SECTION("hammer-on, pull-off, palm mute, dead note, and harmonic flags") {
        Song song;
        song.addTrack(Track("Guitar", Instrument{.name = "Guitar", .kind = InstrumentKind::Fretted},
                            {Staff(Clef::Treble8vb, Tuning::preset("guitar"))}));
        song.appendMeasures(2);
        const Staff& staff = song.track(0).staff(0);

        Note first = staff.frettedNote(3, 5);
        Note hammer = staff.frettedNote(3, 7);
        hammer.effects.legatoFromPrevious = true;
        Note pull = staff.frettedNote(3, 5);
        pull.effects.legatoFromPrevious = true;
        Note pm = staff.frettedNote(4, 5);
        pm.effects.palmMute = true;

        song.track(0).staff(0).measure(0).voices[0].beats = {
            makeBeat(NoteValue::Quarter, {first}),
            makeBeat(NoteValue::Quarter, {hammer}),
            makeBeat(NoteValue::Quarter, {pull}),
            makeBeat(NoteValue::Quarter, {pm}),
        };

        Note dead = staff.frettedNote(5, 3);
        dead.effects.deadNote = true;
        Note harm = staff.frettedNote(2, 12);
        harm.effects.harmonic = Harmonic{.kind = HarmonicKind::Natural, .fretTenths = 120};
        song.track(0).staff(0).measure(1).voices[0].beats = {
            makeBeat(NoteValue::Quarter, {dead}),
            makeBeat(NoteValue::Quarter, {harm}),
            makeBeat(NoteValue::Half),
        };

        const Sequence seq(song);
        const std::vector<PitchRow> rows = notesLaneRows(seq, song, 0, KeySignature{}, false);
        const NotesLaneGeometry geom =
            notesLaneGeometry(PlayedTime(seq, song, fullWin), 0, Caret{}, std::nullopt, rows, kRowH,
                              0.0, static_cast<double>(rows.size()) * kRowH, maxNoteDuration(seq));

        REQUIRE(geom.bars.size() == 6);
        CHECK_FALSE(geom.bars[0].legato);
        CHECK(geom.bars[1].legato); // hammer-on
        CHECK(geom.bars[2].legato); // pull-off
        CHECK(geom.bars[3].palmMute);
        CHECK(geom.bars[4].deadNote);
        CHECK(geom.bars[5].harmonic);

        REQUIRE(geom.joins.size() == 2);
        CHECK(static_cast<double>(geom.joins[0].fromY) ==
              Approx((static_cast<double>(geom.bars[0].row) + 0.5) * kRowH));
        CHECK(static_cast<double>(geom.joins[0].toY) ==
              Approx((static_cast<double>(geom.bars[1].row) + 0.5) * kRowH));
        CHECK(static_cast<double>(geom.joins[1].fromY) ==
              Approx((static_cast<double>(geom.bars[1].row) + 0.5) * kRowH));
        CHECK(static_cast<double>(geom.joins[1].toY) ==
              Approx((static_cast<double>(geom.bars[2].row) + 0.5) * kRowH));
    }
}

TEST_CASE("NotesLaneView paints all note techniques and keeps cached geometry on vertical scroll",
          "[app][lower]") {
    SongToEdit loaded("new");
    ScoreDocument& doc = loaded.score;
    CaretEditor& editor = loaded.editor;

    // Beat 0: bend + palm mute.
    doc.typeDigit(5);
    putSymbol(doc, "bend", "bend", 200);
    editor.toggleEffect(static_cast<int>(NoteEffect::PalmMute));

    // Beat 1: hammer-on from beat 0 + vibrato.
    doc.moveCaret(ScoreDocument::CaretMove::NextBeat);
    doc.typeDigit(7);
    editor.toggleEffect(static_cast<int>(NoteEffect::Legato));
    editor.setVibrato(static_cast<int>(Vibrato::Slight));

    // Beat 2: dead note on another string.
    doc.moveCaret(ScoreDocument::CaretMove::NextBeat);
    doc.moveCaret(ScoreDocument::CaretMove::StringDown);
    doc.typeDigit(5);
    editor.toggleEffect(static_cast<int>(NoteEffect::DeadNote));

    // Beat 3: natural harmonic at fret 7 + slide out downwards.
    doc.moveCaret(ScoreDocument::CaretMove::NextBeat);
    doc.typeDigit(7);
    putSymbol(doc, "harmonic", "natural");
    putSymbol(doc, "slide-out", "down");

    // Measure 1 Beat 0: 16th tremolo picking.
    doc.moveCaret(ScoreDocument::CaretMove::NextBeat);
    doc.typeDigit(7);
    putSymbol(doc, "tremolo", "16");

    // Measure 1 Beat 1: trill.
    doc.moveCaret(ScoreDocument::CaretMove::NextBeat);
    doc.typeDigit(5);
    putSymbol(doc, "trill");

    // Measure 1 Beat 2: whammy bar dive.
    doc.moveCaret(ScoreDocument::CaretMove::NextBeat);
    doc.typeDigit(5);
    putSymbol(doc, "whammy", "dip", 300);

    REQUIRE(loaded.laidOut());

    QQuickWindow window;
    TimeAxis axis;
    axis.setSequence(doc.sequence(), doc.sequenceSong());
    axis.setWidth(600.0);
    axis.showWholeSong();

    NotesLaneView lane(window.contentItem());
    lane.setSize(QSizeF(600.0, 200.0));
    lane.setTrackHues({QVariant::fromValue(QColor(0x17, 0x8f, 0x86))});
    lane.setSurface(QColor(Qt::white));
    lane.setLineColour(QColor(Qt::gray));
    lane.setInk(QColor(Qt::black));
    lane.setAccent(QColor(0x6c, 0x4c, 0xf5));
    lane.setKeyShade(QColor(0x6c, 0x4c, 0xf5, 32));
    lane.setAxis(&axis);
    lane.setDocument(&doc);

    const int paintsBefore = NotesLaneView::paints();
    QImage img(600, 200, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::white);
    {
        QPainter painter(&img);
        lane.paint(&painter);
    }
    CHECK(NotesLaneView::paints() == paintsBefore + 1);
    CHECK(hasInk(img, QColor(Qt::white).rgb()));
    REQUIRE(!lane.geometry().bars.empty());
    REQUIRE(!lane.geometry().pitchPoints.empty());
    REQUIRE(!lane.geometry().joins.empty());

    // Vertical scroll translates at paint time without discarding/recomputing pitchPoints.
    const NotesLaneGeometry cachedBefore = lane.geometry();
    const double scrollBefore = lane.scrollY();
    lane.scrollVerticalBy(28.0);
    CHECK(lane.scrollY() == Approx(scrollBefore + 28.0));
    QImage scrolledImg(600, 200, QImage::Format_ARGB32_Premultiplied);
    scrolledImg.fill(Qt::white);
    {
        QPainter painter(&scrolledImg);
        lane.paint(&painter);
    }
    CHECK(NotesLaneView::paints() == paintsBefore + 2);
    CHECK(hasInk(scrolledImg, QColor(Qt::white).rgb()));
    CHECK(scrolledImg != img);
    CHECK(lane.geometry() == cachedBefore);
}

TEST_CASE("notesLane pure geometry: cell snapping, hit zones, drag preview, and navigation",
          "[app][lower]") {
    using ghostnote::core::Fraction;
    using ghostnote::core::MeasureRepeat;
    using ghostnote::core::RollNoteRef;

    Song song;
    song.addTrack(Track("Guitar", Instrument{.name = "Guitar", .kind = InstrumentKind::Fretted},
                        {Staff(Clef::Treble8vb, Tuning::preset("guitar"))}));
    song.appendMeasures(3);

    const Staff& staff = song.track(0).staff(0);
    // Measure 0: Beat 0 C3+E3+G3 chord (quarter), Beat 1 C3 tied -> Beat 2 C3 (continuation).
    auto& m0v0 = song.track(0).staff(0).measure(0).voices[0];
    Beat b0;
    b0.duration = Duration(NoteValue::Quarter);
    b0.notes.push_back(staff.frettedNote(5, 3)); // C3 = 48
    b0.notes.push_back(staff.frettedNote(4, 2)); // E3 = 52
    b0.notes.push_back(staff.frettedNote(3, 0)); // G3 = 55
    m0v0.beats.push_back(b0);

    Beat b1;
    b1.duration = Duration(NoteValue::Quarter);
    b1.notes.push_back(staff.frettedNote(5, 3));
    m0v0.beats.push_back(b1);

    Beat b2;
    b2.duration = Duration(NoteValue::Quarter);
    Note tiedCont = staff.frettedNote(5, 3);
    tiedCont.effects.tiedFromPrevious = true;
    b2.notes.push_back(tiedCont);
    m0v0.beats.push_back(b2);

    Beat b3;
    b3.duration = Duration(NoteValue::Quarter);
    b3.notes.push_back(staff.frettedNote(1, 8)); // C5 = 72
    m0v0.beats.push_back(b3);

    // Measure 1 repeats measure 0, Measure 2 has D5.
    song.track(0).staff(0).measure(1).repeat = MeasureRepeat::One;
    auto& m2v0 = song.track(0).staff(0).measure(2).voices[0];
    Beat m2b0;
    m2b0.duration = Duration(NoteValue::Half);
    m2b0.notes.push_back(staff.frettedNote(1, 10)); // D5 = 74
    m2v0.beats.push_back(m2b0);

    const Sequence seq(song);
    const std::vector<PitchRow> rows = notesLaneRows(seq, song, 0, KeySignature{}, false);
    const auto rowOf = [&](int key) {
        const auto it = std::ranges::find(rows, key, &PitchRow::key);
        REQUIRE(it != rows.end());
        return static_cast<int>(it - rows.begin());
    };
    const double rowH = 10.0;
    const double viewH = static_cast<double>(rows.size()) * rowH;

    SECTION("notesLaneCellAt handles zoom snapping, measure repeats, and bounds") {
        // 1 measure (2s) = 120 px -> beat = 30px, 1/8 = 15px (< 24px), so step = 1/4.
        const TimeWindow narrow{.start = 0.0, .pixelsPerSecond = 60.0, .width = 400.0};
        const int row60 = rowOf(60);
        const auto c0 = notesLaneCellAt(PlayedTime(seq, song, narrow), rows, rowH, 0.0, 5.0,
                                        (row60 + 0.5) * rowH, 0, 0);
        REQUIRE(c0.has_value());
        CHECK(c0->measure == 0);
        CHECK(c0->offset == Fraction(0, 1));
        CHECK(c0->step == Fraction(1, 4));
        CHECK(c0->key == 60);

        // Repeat measure 1 (starts at 2.0s = x=120px) resolves sourceMeasure to 0 via repeatSource.
        const auto cRep = notesLaneCellAt(PlayedTime(seq, song, narrow), rows, rowH, 0.0, 125.0,
                                          (row60 + 0.5) * rowH, 0, 0);
        REQUIRE(cRep.has_value());
        CHECK(cRep->measure == 0);
        CHECK(cRep->x == Approx(120.0));
        CHECK(cRep->width == Approx(30.0));

        // Wide zoom: 1 measure (2s) = 480px -> 1/4 = 120px, 1/8 = 60px, 1/16 = 30px >= 24px!
        const TimeWindow wide{.start = 0.0, .pixelsPerSecond = 240.0, .width = 1600.0};
        const auto c16 = notesLaneCellAt(PlayedTime(seq, song, wide), rows, rowH, 0.0, 35.0,
                                         (row60 + 0.5) * rowH, 0, 0);
        REQUIRE(c16.has_value());
        CHECK(c16->step == Fraction(1, 16));
        CHECK(c16->offset == Fraction(1, 16));

        // At 24 pixels per cell the straight grid can reach the shortest input value.
        const TimeWindow fine{.start = 0.0, .pixelsPerSecond = 384.0, .width = 800.0};
        const TimeWindow finer{.start = 0.0, .pixelsPerSecond = 768.0, .width = 800.0};
        CHECK(notesLaneSnapStep(PlayedTime(seq, song, fine), 0) == Fraction(1, 32));
        CHECK(notesLaneSnapStep(PlayedTime(seq, song, finer), 0) == Fraction(1, 64));
        const auto c64 = notesLaneCellAt(PlayedTime(seq, song, finer), rows, rowH, 0.0, 25.0,
                                         (row60 + 0.5) * rowH);
        REQUIRE(c64);
        CHECK(c64->offset == Fraction(1, 64));

        // Invalid / out of bounds -> nullopt.
        CHECK_FALSE(
            notesLaneCellAt(PlayedTime(seq, song, narrow), rows, rowH, 0.0, -1.0, 5.0).has_value());
        CHECK_FALSE(notesLaneCellAt(PlayedTime(seq, song, narrow), rows, rowH, 0.0, 410.0, 5.0)
                        .has_value());
        CHECK_FALSE(
            notesLaneCellAt(PlayedTime(seq, song, narrow), rows, rowH, 0.0, 5.0, -2.0).has_value());
        CHECK_FALSE(notesLaneCellAt(PlayedTime(seq, song, narrow), rows, rowH, 0.0, 380.0, 5.0)
                        .has_value());
    }

    SECTION("NoteBar::ref(), selectedNotes, drag preview, and hitNoteBarZone") {
        const TimeWindow win{.start = 0.0, .pixelsPerSecond = 120.0, .width = 800.0};
        const Caret caret{};
        const RollNoteRef c4{
            .track = 0, .staff = 0, .measure = 0, .voice = 0, .beat = 0, .note = 0};
        const RollNoteRef e4{
            .track = 0, .staff = 0, .measure = 0, .voice = 0, .beat = 0, .note = 1};
        const std::vector<RollNoteRef> sel{e4};

        const NotesLaneGeometry geom =
            notesLaneGeometry(PlayedTime(seq, song, win), 0, caret, std::nullopt, rows, rowH, 0.0,
                              viewH, 2.0, sel, nullptr);
        const auto e4It =
            std::ranges::find_if(geom.bars, [&](const NoteBar& b) { return b.ref() == e4; });
        REQUIRE(e4It != geom.bars.end());
        CHECK(e4It->selected);
        const auto c4It =
            std::ranges::find_if(geom.bars, [&](const NoteBar& b) { return b.ref() == c4; });
        REQUIRE(c4It != geom.bars.end());
        CHECK_FALSE(c4It->selected);

        // Hit zone: left half -> Body, right edge -> RightEdge; ghost bar -> always Body.
        const std::size_t eIdx = static_cast<std::size_t>(e4It - geom.bars.begin());
        const auto bodyHit = hitNoteBarZone(geom.bars, static_cast<double>(e4It->x) + 2.0,
                                            (e4It->row + 0.5) * rowH, rowH, 0.0, 6.0);
        REQUIRE(bodyHit.has_value());
        CHECK(bodyHit->first == eIdx);
        CHECK(bodyHit->second == NoteBarHitZone::Body);

        const auto edgeHit = hitNoteBarZone(
            geom.bars, static_cast<double>(e4It->x) + static_cast<double>(e4It->width) - 1.5,
            (e4It->row + 0.5) * rowH, rowH, 0.0, 6.0);
        REQUIRE(edgeHit.has_value());
        CHECK(edgeHit->second == NoteBarHitZone::RightEdge);

        std::vector<NoteBar> ghostOnly{
            NoteBar{.x = 10.0f, .width = 40.0f, .row = 0, .ghost = true}};
        const auto ghostEdge = hitNoteBarZone(ghostOnly, 49.0, 5.0, 10.0, 0.0, 6.0);
        REQUIRE(ghostEdge.has_value());
        CHECK(ghostEdge->second == NoteBarHitZone::Body);

        // Drag move preview offsets targets without mutating song.
        const NotesLaneDrag moveDrag{.kind = NotesLaneDragKind::Move,
                                     .anchor = c4,
                                     .deltaX = 48.0,
                                     .deltaRow = -2,
                                     .targets = {c4, e4}};
        const NotesLaneGeometry movedGeom =
            notesLaneGeometry(PlayedTime(seq, song, win), 0, caret, std::nullopt, rows, rowH, 0.0,
                              viewH, 2.0, sel, &moveDrag);
        const auto movedC4 =
            std::ranges::find_if(movedGeom.bars, [&](const NoteBar& b) { return b.ref() == c4; });
        const auto movedE4 =
            std::ranges::find_if(movedGeom.bars, [&](const NoteBar& b) { return b.ref() == e4; });
        REQUIRE(movedC4 != movedGeom.bars.end());
        REQUIRE(movedE4 != movedGeom.bars.end());
        CHECK(static_cast<double>(movedC4->x) == Approx(static_cast<double>(c4It->x) + 48.0));
        CHECK(movedC4->row == c4It->row - 2);
        CHECK(static_cast<double>(movedE4->x) == Approx(static_cast<double>(e4It->x) + 48.0));
        CHECK(movedE4->row == e4It->row - 2);

        // Drag resize preview updates target width.
        const NotesLaneDrag resizeDrag{
            .kind = NotesLaneDragKind::Resize, .anchor = e4, .deltaWidth = 30.0, .targets = {e4}};
        const NotesLaneGeometry resizedGeom =
            notesLaneGeometry(PlayedTime(seq, song, win), 0, caret, std::nullopt, rows, rowH, 0.0,
                              viewH, 2.0, sel, &resizeDrag);
        const auto resizedE4 =
            std::ranges::find_if(resizedGeom.bars, [&](const NoteBar& b) { return b.ref() == e4; });
        REQUIRE(resizedE4 != resizedGeom.bars.end());
        CHECK(static_cast<double>(resizedE4->width) ==
              Approx(static_cast<double>(e4It->width) + 30.0));
    }

    SECTION("notesLaneOrderedNotes and notesLaneNavigate") {
        const std::vector<RollNoteRef> ordered = notesLaneOrderedNotes(song, 0, 0, 0);
        // 3 chord notes in beat 0 + beat 1 attack (beat 2 continuation skipped) + beat 3 + measure
        // 2 beat 0 = 6 Repeat measure 1 skipped so written notes aren't duplicated.
        REQUIRE(ordered.size() == 6);
        CHECK(ordered[0] == RollNoteRef{0, 0, 0, 0, 0, 0}); // C3
        CHECK(ordered[1] == RollNoteRef{0, 0, 0, 0, 0, 1}); // E3
        CHECK(ordered[2] == RollNoteRef{0, 0, 0, 0, 0, 2}); // G3
        CHECK(ordered[3] == RollNoteRef{0, 0, 0, 0, 1, 0}); // C3 tied attack
        CHECK(ordered[4] == RollNoteRef{0, 0, 0, 0, 3, 0}); // C5
        CHECK(ordered[5] == RollNoteRef{0, 0, 2, 0, 0, 0}); // D5

        // Left / Right boundaries & chronological traversal.
        CHECK_FALSE(notesLaneNavigate(song, ordered[0], -1, 0).has_value());
        CHECK(notesLaneNavigate(song, ordered[0], 1, 0) == ordered[1]);
        CHECK(notesLaneNavigate(song, ordered[3], 1, 0) == ordered[4]);
        CHECK_FALSE(notesLaneNavigate(song, ordered[5], 1, 0).has_value());

        // Up / Down prefers chord neighbor sorted by pitch, then nearest pitch across song.
        CHECK(notesLaneNavigate(song, ordered[0], 0, 1) == ordered[1]); // C3 -> E3 in chord
        CHECK(notesLaneNavigate(song, ordered[1], 0, 1) == ordered[2]); // E3 -> G3 in chord
        CHECK(notesLaneNavigate(song, ordered[2], 0, 1) == ordered[4]); // G3 -> C5 nearest higher
        CHECK(notesLaneNavigate(song, ordered[4], 0, 1) == ordered[5]); // C5 -> D5
        CHECK_FALSE(notesLaneNavigate(song, ordered[5], 0, 1).has_value());
        CHECK(notesLaneNavigate(song, ordered[2], 0, -1) == ordered[1]); // G3 -> E3 in chord
        CHECK(notesLaneNavigate(song, ordered[1], 0, -1) == ordered[0]); // E3 -> C3 in chord
        CHECK_FALSE(notesLaneNavigate(song, ordered[0], 0, -1).has_value());
    }
}

TEST_CASE("notes lane preserves off-grid attacks and edits below a sixteenth", "[app][lower]") {
    using ghostnote::core::Fraction;
    SongToEdit loaded("new");
    ScoreDocument& doc = loaded.score;
    doc.setInputValue(16);
    doc.addRollNoteAt(0, 0, 0, 0, 1, 16, 67);
    REQUIRE(loaded.laidOut());
    const Song before = *doc.song();
    QQuickWindow window;
    TimeAxis axis;
    axis.setSequence(doc.sequence(), doc.sequenceSong());
    axis.setWidth(800.0);
    axis.zoomAround(3.0, 0.0);
    NotesLaneView lane(window.contentItem());
    lane.setSize(QSizeF(800.0, 220.0));
    lane.setAxis(&axis);
    lane.setDocument(&doc);
    lane.centreOnCaret();
    QImage image(800, 220, QImage::Format_ARGB32_Premultiplied);
    {
        QPainter painter(&image);
        lane.paint(&painter);
    }
    REQUIRE(lane.bars().size() == 1);
    const NoteBar bar = lane.bars().front();
    const double left = static_cast<double>(bar.x);
    const double right = left + static_cast<double>(bar.width);
    const double writtenWidth = static_cast<double>(bar.writtenWidth);
    const double y = (bar.row + 0.5) * lane.rowHeight() - lane.scrollY();
    const auto gesture = [&](QPointF from, QPointF to) {
        QMouseEvent press(QEvent::MouseButtonPress, from, from, Qt::LeftButton, Qt::LeftButton,
                          Qt::NoModifier);
        QCoreApplication::sendEvent(&lane, &press);
        if (from != to) {
            QMouseEvent move(QEvent::MouseMove, to, to, Qt::NoButton, Qt::LeftButton,
                             Qt::NoModifier);
            QCoreApplication::sendEvent(&lane, &move);
            CHECK(*doc.song() == before);
            QPainter painter(&image);
            lane.paint(&painter);
            REQUIRE(lane.bars().size() == 1);
            const auto& preview = lane.bars().front();
            if (from.y() == to.y()) {
                CHECK(static_cast<double>(preview.width) == Approx(to.x() - left).margin(0.1));
            } else {
                CHECK(static_cast<double>(preview.x) == Approx(left));
                CHECK(preview.row == bar.row + 1);
            }
        }
        QMouseEvent release(QEvent::MouseButtonRelease, to, to, Qt::LeftButton, Qt::NoButton,
                            Qt::NoModifier);
        QCoreApplication::sendEvent(&lane, &release);
    };
    const auto checkNote = [&](Fraction offset, NoteValue value, int key) {
        REQUIRE(loaded.laidOut());
        REQUIRE(doc.rollSelection().size() == 1);
        const auto ref = doc.rollSelection().front();
        const auto& voice = doc.song()->track(0).staff(0).measure(0).voices[0];
        REQUIRE(ref.beat < voice.beats.size());
        CHECK(voice.startOf(ref.beat) == offset);
        CHECK(voice.beats[ref.beat].duration == Duration(value));
        CHECK(voice.beats[ref.beat].notes.at(ref.note).pitch.midiNumber() == key);
        doc.undo();
        REQUIRE(loaded.laidOut());
        CHECK(*doc.song() == before);
    };
    SECTION("vertical drag with a little hand movement keeps the written onset") {
        const QPointF body(left + 4.0, y);
        gesture(body, body + QPointF(1.0, lane.rowHeight()));
        checkNote(Fraction(1, 16), NoteValue::Sixteenth, 66);
    }
    SECTION("fixed grid resizes by dragging the right edge at a modest zoom") {
        REQUIRE(lane.setProperty("gridDenominator", 32));
        gesture({right - 1.0, y}, {left + writtenWidth * 0.5, y});
        checkNote(Fraction(1, 16), NoteValue::ThirtySecond, 67);
    }
    SECTION("automatic snap lets a short note shrink inside a coarse cell") {
        gesture({right - 1.0, y}, {left + writtenWidth * 0.25, y});
        checkNote(Fraction(1, 16), NoteValue::SixtyFourth, 67);
    }
    SECTION("fixed grid inserts one cell even after a longer note") {
        REQUIRE(lane.setProperty("clickWrites", true));
        REQUIRE(lane.setProperty("gridDenominator", 64));
        doc.clearRollSelection(); // with notes selected, a click lets them go
        const QPointF cell(left + writtenWidth * 2.375, y);
        QHoverEvent hover(QEvent::HoverMove, cell, cell, cell);
        QCoreApplication::sendEvent(&lane, &hover);
        image.fill(Qt::transparent);
        {
            QPainter painter(&image);
            lane.paint(&painter);
        }
        const auto pixel = cell.toPoint();
        CHECK(image.pixelColor(pixel).alpha() >
              image.pixelColor(pixel + QPoint(qRound(writtenWidth * 0.25), 0)).alpha());
        gesture(cell, cell);
        checkNote(Fraction(13, 64), NoteValue::SixtyFourth, 67);
    }
    SECTION("keyboard nudges use the chosen step") {
        REQUIRE(lane.setProperty("gridDenominator", 64));
        lane.moveSelectionByGrid(1);
        checkNote(Fraction(5, 64), NoteValue::Sixteenth, 67);
    }
    SECTION("fixed grid resizes by keyboard") {
        REQUIRE(lane.setProperty("gridDenominator", 32));
        lane.resizeSelectionByGrid(-1);
        checkNote(Fraction(1, 16), NoteValue::ThirtySecond, 67);
    }
}

TEST_CASE("NotesLaneView interactive mouse gestures, Escape cancel, context menu, and keys",
          "[app][lower]") {
    SongToEdit loaded("new");
    ScoreDocument& doc = loaded.score;
    doc.typeDigit(0); // open 6th string E2 (MIDI 40) at measure 0 beat 0
    REQUIRE(loaded.laidOut());

    QQuickWindow window;
    TimeAxis axis;
    axis.setSequence(doc.sequence(), doc.sequenceSong());
    axis.setWidth(800.0);
    axis.showWholeSong();

    NotesLaneView lane(window.contentItem());
    lane.setSize(QSizeF(800.0, 220.0));
    lane.setTrackHues({QVariant::fromValue(QColor(0x17, 0x8f, 0x86))});
    lane.setAxis(&axis);
    lane.setDocument(&doc);
    lane.centreOnCaret();
    lane.setVisible(true);

    // Ensure geometry & rows are populated.
    QImage dummy(800, 220, QImage::Format_ARGB32_Premultiplied);
    {
        QPainter painter(&dummy);
        lane.paint(&painter);
    }
    REQUIRE(lane.bars().size() == 1);
    const NoteBar origBar = lane.bars().front();
    const double barCenterY = (origBar.row + 0.5) * lane.rowHeight() - lane.scrollY();

    auto sendMouse = [&](QEvent::Type type, const QPointF& pos, Qt::MouseButton btn,
                         Qt::MouseButtons btns, Qt::KeyboardModifiers mods = Qt::NoModifier) {
        QMouseEvent ev(type, pos, pos, btn, btns, mods);
        QCoreApplication::sendEvent(&lane, &ev);
    };

    // Drag start -> Escape cancels preview without mutating song.
    const Song songBeforeDrag = *doc.song();
    const QString undoBeforeDrag = doc.undoName();
    const QPointF bodyPos(static_cast<double>(origBar.x) + static_cast<double>(origBar.width) * 0.4,
                          barCenterY);
    sendMouse(QEvent::MouseButtonPress, bodyPos, Qt::LeftButton, Qt::LeftButton);
    sendMouse(QEvent::MouseMove, bodyPos + QPointF(60.0, -lane.rowHeight()), Qt::NoButton,
              Qt::LeftButton);
    {
        QPainter painter(&dummy);
        lane.paint(&painter);
    }
    REQUIRE(lane.bars().size() == 1);
    CHECK(lane.bars().front().row < origBar.row);
    CHECK(doc.song()
              ->track(0)
              .staff(0)
              .measure(0)
              .voices[0]
              .beats[0]
              .notes.front()
              .pitch.midiNumber() == 64);
    CHECK(*doc.song() == songBeforeDrag);

    QKeyEvent escKey(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QCoreApplication::sendEvent(&lane, &escKey);
    {
        QPainter painter(&dummy);
        lane.paint(&painter);
    }
    CHECK(lane.bars().front().row == origBar.row);
    CHECK(doc.undoName() == undoBeforeDrag); // cancelled drag produced no edit

    // Click empty cell -> adds note, once none is selected.
    doc.clearRollSelection();
    const double targetY = barCenterY - 2.0 * lane.rowHeight();
    const QPointF emptyPos(
        static_cast<double>(origBar.x) + static_cast<double>(origBar.width) + 20.0, targetY);
    // Only when the player lets the mouse write: else it just lets go of the notes.
    sendMouse(QEvent::MouseButtonPress, emptyPos, Qt::LeftButton, Qt::LeftButton);
    sendMouse(QEvent::MouseButtonRelease, emptyPos, Qt::LeftButton, Qt::NoButton);
    CHECK(*doc.song() == songBeforeDrag);
    REQUIRE(lane.setProperty("clickWrites", true));
    sendMouse(QEvent::MouseButtonPress, emptyPos, Qt::LeftButton, Qt::LeftButton);
    sendMouse(QEvent::MouseButtonRelease, emptyPos, Qt::LeftButton, Qt::NoButton);
    REQUIRE(loaded.laidOut());
    axis.setSequence(doc.sequence(), doc.sequenceSong());
    CHECK(doc.hasRollSelection());
    CHECK(doc.rollSelectionCount() == 1);
    {
        QPainter painter(&dummy);
        lane.paint(&painter);
    }
    CHECK(lane.bars().size() >= 2);

    // Hover cursors on empty space, bar body, and right resize edge.
    const NoteBar addedBar = lane.bars().back();
    const double addedY = (addedBar.row + 0.5) * lane.rowHeight() - lane.scrollY();
    const QPointF addedPos(static_cast<double>(addedBar.x) + 4.0, addedY);
    const QPointF edgePos(static_cast<double>(addedBar.x) +
                              static_cast<double>(std::max(addedBar.width, 3.0f)) - 1.5,
                          addedY);
    const QPointF blankPos(static_cast<double>(addedBar.x) + 120.0, targetY);

    QHoverEvent hoverBlank(QEvent::HoverMove, blankPos, blankPos, blankPos);
    QCoreApplication::sendEvent(&lane, &hoverBlank);
    CHECK(lane.cursor().shape() == Qt::ArrowCursor);

    QHoverEvent hoverBody(QEvent::HoverMove, addedPos, addedPos, blankPos);
    QCoreApplication::sendEvent(&lane, &hoverBody);
    CHECK(lane.cursor().shape() == Qt::OpenHandCursor);

    QHoverEvent hoverEdge(QEvent::HoverMove, edgePos, edgePos, addedPos);
    QCoreApplication::sendEvent(&lane, &hoverEdge);
    CHECK(lane.cursor().shape() == Qt::SizeHorCursor);

    // Body drag move commit & right-edge resize drag commit.
    sendMouse(QEvent::MouseButtonPress, addedPos, Qt::LeftButton, Qt::LeftButton);
    sendMouse(QEvent::MouseMove, addedPos + QPointF(26.0, 0.0), Qt::NoButton, Qt::LeftButton);
    sendMouse(QEvent::MouseButtonRelease, addedPos + QPointF(26.0, 0.0), Qt::LeftButton,
              Qt::NoButton);
    REQUIRE(loaded.laidOut());
    axis.setSequence(doc.sequence(), doc.sequenceSong());
    CHECK(doc.undoName() == ScoreDocument::tr("Move note"));
    {
        QPainter painter(&dummy);
        lane.paint(&painter);
    }

    const NoteBar movedBar = lane.bars().back();
    const double movedY = (movedBar.row + 0.5) * lane.rowHeight() - lane.scrollY();
    const QPointF movedEdge(static_cast<double>(movedBar.x) +
                                static_cast<double>(std::max(movedBar.width, 3.0f)) - 1.5,
                            movedY);
    sendMouse(QEvent::MouseButtonPress, movedEdge, Qt::LeftButton, Qt::LeftButton);
    sendMouse(QEvent::MouseMove, movedEdge + QPointF(26.0, 0.0), Qt::NoButton, Qt::LeftButton);
    sendMouse(QEvent::MouseButtonRelease, movedEdge + QPointF(26.0, 0.0), Qt::LeftButton,
              Qt::NoButton);
    REQUIRE(loaded.laidOut());
    axis.setSequence(doc.sequence(), doc.sequenceSong());
    CHECK(doc.undoName() == ScoreDocument::tr("Resize note"));
    {
        QPainter painter(&dummy);
        lane.paint(&painter);
    }

    // Keyboard: Alt+Up transposes, Delete removes selected note; Escape clears roll selection.
    const NoteBar finalBar = lane.bars().back();
    const QPointF finalPos(static_cast<double>(finalBar.x) + 4.0,
                           (finalBar.row + 0.5) * lane.rowHeight() - lane.scrollY());

    // Right-click note -> contextMenuRequested(onNote=true); right-click empty -> canAddHere=true.
    struct ContextEvent {
        bool onNote = false;
        bool fretted = false;
        bool canAddHere = false;
    };
    std::vector<ContextEvent> ctxEvents;
    QObject::connect(&lane, &NotesLaneView::contextMenuRequested,
                     [&](qreal, qreal, bool onNote, bool fretted, bool canAddHere) {
                         ctxEvents.push_back({onNote, fretted, canAddHere});
                     });
    sendMouse(QEvent::MouseButtonPress, finalPos, Qt::RightButton, Qt::RightButton);
    REQUIRE(ctxEvents.size() == 1);
    CHECK(ctxEvents.back().onNote);

    sendMouse(QEvent::MouseButtonPress, blankPos + QPointF(80.0, 0.0), Qt::RightButton,
              Qt::RightButton);
    REQUIRE(ctxEvents.size() == 2);
    CHECK_FALSE(ctxEvents.back().onNote);
    CHECK(ctxEvents.back().canAddHere);

    sendMouse(QEvent::MouseButtonPress, finalPos, Qt::LeftButton, Qt::LeftButton);
    sendMouse(QEvent::MouseButtonRelease, finalPos, Qt::LeftButton, Qt::NoButton);
    REQUIRE(doc.rollSelectionCount() == 1);
    QKeyEvent altUpKey(QEvent::KeyPress, Qt::Key_Up, Qt::AltModifier);
    QCoreApplication::sendEvent(&lane, &altUpKey);
    CHECK(doc.undoName() == ScoreDocument::tr("Transpose"));
    REQUIRE(loaded.laidOut());
    axis.setSequence(doc.sequence(), doc.sequenceSong());
    {
        QPainter painter(&dummy);
        lane.paint(&painter);
    }
    const NoteBar transposedBar = lane.bars().back();
    const QPointF transposedPos(static_cast<double>(transposedBar.x) + 4.0,
                                (transposedBar.row + 0.5) * lane.rowHeight() - lane.scrollY());

    QKeyEvent escSel(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QCoreApplication::sendEvent(&lane, &escSel);
    CHECK_FALSE(doc.hasRollSelection());

    sendMouse(QEvent::MouseButtonPress, transposedPos, Qt::LeftButton, Qt::LeftButton);
    sendMouse(QEvent::MouseButtonRelease, transposedPos, Qt::LeftButton, Qt::NoButton);
    REQUIRE(doc.rollSelectionCount() == 1);
    const std::size_t countBeforeDel =
        doc.song()->track(0).staff(0).measure(0).voices[0].beats.size();
    QKeyEvent delKey(QEvent::KeyPress, Qt::Key_Delete, Qt::NoModifier);
    QCoreApplication::sendEvent(&lane, &delKey);
    CHECK_FALSE(doc.hasRollSelection());
    CHECK(doc.undoName() == ScoreDocument::tr("Delete note"));
    CHECK(countBeforeDel >= 1);
}

TEST_CASE("Notes lane played timing: writtenX/width, PlayedStart/Length preview, snap, and nudging",
          "[app][lower]") {
    using ghostnote::core::NoteTiming;
    using ghostnote::core::RollNoteRef;

    // Part 1: pure geometry writtenX / writtenWidth / timingOverride and PlayedStart/PlayedLength
    // preview.
    {
        Song song;
        song.addTrack(Track("Guitar", Instrument{.name = "Guitar", .kind = InstrumentKind::Fretted},
                            {Staff(Clef::Treble8vb, Tuning::preset("guitar"))}));
        song.appendMeasures(2);
        const Staff& staff = song.track(0).staff(0);

        // Measure 0 at 120 BPM (2.0s per whole, 1920 ticks = 240 px at 120 px/s -> 8 ticks/px).
        // beat 0 (0.0s, quarter = 480 ticks): +240 startOffset (0.25s = +30 px), playedLength=240
        // (0.25s = 30 px)
        Note shifted = staff.frettedNote(3, 5);
        shifted.effects.timing = NoteTiming{.startOffset = 240, .playedLength = 240};

        // beat 1 (0.5s, quarter = 480 ticks): -120 startOffset (-0.125s = -15 px), playedLength=0
        Note early = staff.frettedNote(2, 3);
        early.effects.timing = NoteTiming{.startOffset = -120, .playedLength = 0};

        song.track(0).staff(0).measure(0).voices[0].beats = {
            makeBeat(NoteValue::Quarter, {shifted}),
            makeBeat(NoteValue::Quarter, {early}),
            makeBeat(NoteValue::Half),
        };

        const Sequence seq(song);
        const std::vector<PitchRow> rows = notesLaneRows(seq, song, 0, KeySignature{}, false);
        const TimeWindow win{.start = 0.0, .pixelsPerSecond = 120.0, .width = 600.0};
        const double rowH = 12.0;
        const NotesLaneGeometry geom =
            notesLaneGeometry(PlayedTime(seq, song, win), 0, Caret{}, std::nullopt, rows, rowH, 0.0,
                              static_cast<double>(rows.size()) * rowH, maxNoteDuration(seq));

        REQUIRE(geom.bars.size() == 2);
        // Sorted by played start: beat 1 (0.375s = 45px) comes before beat 0 (0.25s = 30px)!
        const NoteBar& firstBar = geom.bars[0];
        const NoteBar& secondBar = geom.bars[1];

        CHECK(firstBar.beat == 0); // 0.25s = 30px
        CHECK(static_cast<double>(firstBar.x) == Approx(30.0));
        CHECK(static_cast<double>(firstBar.width) == Approx(30.0));
        CHECK(static_cast<double>(firstBar.writtenX) == Approx(0.0));
        CHECK(static_cast<double>(firstBar.writtenWidth) == Approx(60.0));
        CHECK(firstBar.hasCustomTiming());
        CHECK(firstBar.timingOverride.hasStartOffset());
        CHECK(firstBar.timingOverride.hasPlayedLength());

        CHECK(secondBar.beat == 1); // written 0.5s = 60px, played 0.375s = 45px
        CHECK(static_cast<double>(secondBar.x) == Approx(45.0));
        CHECK(static_cast<double>(secondBar.width) == Approx(60.0));
        CHECK(static_cast<double>(secondBar.writtenX) == Approx(60.0));
        CHECK(static_cast<double>(secondBar.writtenWidth) == Approx(60.0));
        CHECK(secondBar.hasCustomTiming());
        CHECK(secondBar.timingOverride.hasStartOffset());
        CHECK_FALSE(secondBar.timingOverride.hasPlayedLength());

        // PlayedStart preview shifts only x, leaving writtenX, writtenWidth, and row anchored.
        const NotesLaneDrag playedStartDrag{
            .kind = NotesLaneDragKind::PlayedStart,
            .anchor = firstBar.ref(),
            .deltaX = 18.0,
            .deltaRow = -3, // ignored by PlayedStart
            .targets = {firstBar.ref(), secondBar.ref()},
        };
        const NotesLaneGeometry startPreview = notesLaneGeometry(
            PlayedTime(seq, song, win), 0, Caret{}, std::nullopt, rows, rowH, 0.0,
            static_cast<double>(rows.size()) * rowH, maxNoteDuration(seq), {}, &playedStartDrag);
        REQUIRE(startPreview.bars.size() == 2);
        CHECK(static_cast<double>(startPreview.bars[0].x) == Approx(48.0));
        CHECK(static_cast<double>(startPreview.bars[0].writtenX) == Approx(0.0));
        CHECK(static_cast<double>(startPreview.bars[0].writtenWidth) == Approx(60.0));
        CHECK(startPreview.bars[0].row == firstBar.row);
        CHECK(static_cast<double>(startPreview.bars[1].x) == Approx(63.0));
        CHECK(static_cast<double>(startPreview.bars[1].writtenX) == Approx(60.0));
        CHECK(startPreview.bars[1].row == secondBar.row);

        // PlayedLength preview changes only width, leaving writtenWidth and writtenX anchored.
        const NotesLaneDrag playedLenDrag{
            .kind = NotesLaneDragKind::PlayedLength,
            .anchor = firstBar.ref(),
            .deltaWidth = 24.0,
            .targets = {firstBar.ref()},
        };
        const NotesLaneGeometry lenPreview = notesLaneGeometry(
            PlayedTime(seq, song, win), 0, Caret{}, std::nullopt, rows, rowH, 0.0,
            static_cast<double>(rows.size()) * rowH, maxNoteDuration(seq), {}, &playedLenDrag);
        REQUIRE(lenPreview.bars.size() == 2);
        CHECK(static_cast<double>(lenPreview.bars[0].width) == Approx(54.0));
        CHECK(static_cast<double>(lenPreview.bars[0].writtenX) == Approx(0.0));
        CHECK(static_cast<double>(lenPreview.bars[0].writtenWidth) == Approx(60.0));
    }

    // Part 2: interactive NotesLaneView in Played mode (drag startOffset with 4px written snap,
    // right-edge playedLength drag, multi-selection compound undo, 30-tick nudges, Escape cancel,
    // and painted written lines / custom markers).
    SongToEdit loaded("new");
    ScoreDocument& doc = loaded.score;
    doc.addRollNoteAt(0, 0, 0, 0, 0, 1, 52); // beat 0 E3
    doc.addRollNoteAt(0, 0, 0, 0, 1, 4, 55); // beat 1 G3
    REQUIRE(loaded.laidOut());

    QQuickWindow window;
    TimeAxis axis;
    axis.setSequence(doc.sequence(), doc.sequenceSong());
    axis.setWidth(960.0); // 4 measures at 120 BPM = 8s -> 120 px/s -> 8 ticks/px
    axis.showWholeSong();

    NotesLaneView lane(window.contentItem());
    lane.setSize(QSizeF(960.0, 220.0));
    lane.setTrackHues({QVariant::fromValue(QColor(0x17, 0x8f, 0x86))});
    lane.setSurface(QColor(Qt::white));
    lane.setLineColour(QColor(Qt::gray));
    lane.setInk(QColor(Qt::black));
    lane.setAccent(QColor(0x6c, 0x4c, 0xf5));
    lane.setKeyShade(QColor(0x6c, 0x4c, 0xf5, 32));
    lane.setAxis(&axis);
    lane.setDocument(&doc);
    lane.centreOnCaret();
    lane.setVisible(true);

    int playedModeSignals = 0;
    QObject::connect(&lane, &NotesLaneView::playedModeChanged, [&] { ++playedModeSignals; });
    CHECK_FALSE(lane.playedMode());
    lane.setPlayedMode(true);
    CHECK(lane.playedMode());
    CHECK(playedModeSignals == 1);

    QImage img(960, 220, QImage::Format_ARGB32_Premultiplied);
    auto repaintLane = [&] {
        img.fill(Qt::white);
        QPainter painter(&img);
        lane.paint(&painter);
    };
    auto sendMouse = [&](QEvent::Type type, const QPointF& pos, Qt::MouseButton btn,
                         Qt::MouseButtons btns, Qt::KeyboardModifiers mods = Qt::NoModifier) {
        QMouseEvent ev(type, pos, pos, btn, btns, mods);
        QCoreApplication::sendEvent(&lane, &ev);
    };

    repaintLane();
    REQUIRE(lane.bars().size() == 2);
    const NoteBar bar0 = lane.bars()[0];
    const NoteBar bar1 = lane.bars()[1];
    const double bar0Y = (static_cast<double>(bar0.row) + 0.5) * lane.rowHeight() - lane.scrollY();
    const double bar1Y = (static_cast<double>(bar1.row) + 0.5) * lane.rowHeight() - lane.scrollY();

    // Drag body in Played mode vertically + horizontally: pitch stays locked, startOffset shifts.
    const QPointF press0(static_cast<double>(bar0.x) + static_cast<double>(bar0.width) * 0.4,
                         bar0Y);
    sendMouse(QEvent::MouseButtonPress, press0, Qt::LeftButton, Qt::LeftButton);
    sendMouse(QEvent::MouseMove, press0 + QPointF(24.0, -2.0 * lane.rowHeight()), Qt::NoButton,
              Qt::LeftButton);
    repaintLane();
    CHECK(lane.bars()[0].row == bar0.row); // pitch row locked in Played mode
    CHECK(static_cast<double>(lane.bars()[0].writtenX) == Approx(static_cast<double>(bar0.x)));

    // Escape cancels without mutating song.
    const Song songBeforeEsc = *doc.song();
    QKeyEvent escKey(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QCoreApplication::sendEvent(&lane, &escKey);
    CHECK(*doc.song() == songBeforeEsc);

    // mouseUngrabEvent also cancels active drag without mutating song.
    sendMouse(QEvent::MouseButtonPress, press0, Qt::LeftButton, Qt::LeftButton);
    sendMouse(QEvent::MouseMove, press0 + QPointF(24.0, 0.0), Qt::NoButton, Qt::LeftButton);
    QEvent ungrab(QEvent::UngrabMouse);
    QCoreApplication::sendEvent(&lane, &ungrab);
    CHECK(*doc.song() == songBeforeEsc);

    // Commit PlayedStart body drag (+30 px -> +120 ticks at 4 ticks/px? Compute exact from bar0).
    sendMouse(QEvent::MouseButtonPress, press0, Qt::LeftButton, Qt::LeftButton);
    sendMouse(QEvent::MouseMove, press0 + QPointF(20.0, -lane.rowHeight()), Qt::NoButton,
              Qt::LeftButton);
    sendMouse(QEvent::MouseButtonRelease, press0 + QPointF(20.0, -lane.rowHeight()), Qt::LeftButton,
              Qt::NoButton);
    REQUIRE(loaded.laidOut());
    axis.setSequence(doc.sequence(), doc.sequenceSong());
    CHECK(doc.undoName() == ScoreDocument::tr("Change note timing"));
    const NoteTiming tAfterBody =
        doc.song()->track(0).staff(0).measure(0).voices[0].beats[0].notes[0].effects.timing;
    CHECK(tAfterBody.startOffset > 0);
    CHECK(tAfterBody.playedLength == 0);
    CHECK(doc.song()->track(0).staff(0).measure(0).voices[0].beats[0].notes[0].pitch.midiNumber() ==
          52);

    // Paint after custom startOffset shows custom marker and written line cleanly.
    repaintLane();
    CHECK(hasInk(img, QColor(Qt::white).rgb()));
    REQUIRE(lane.bars().size() == 2);
    const NoteBar shiftedBar0 = lane.bars()[0];
    CHECK(shiftedBar0.hasCustomTiming());
    CHECK(shiftedBar0.timingOverride.hasStartOffset());

    // Drag bar0 back to within 3 px of writtenX -> soft-snaps to startOffset == 0!
    const double shiftedY =
        (static_cast<double>(shiftedBar0.row) + 0.5) * lane.rowHeight() - lane.scrollY();
    const QPointF shiftedPress(static_cast<double>(shiftedBar0.x) + 6.0, shiftedY);
    const double deltaBackToNearWritten =
        (static_cast<double>(shiftedBar0.writtenX) + 2.5) - static_cast<double>(shiftedBar0.x);
    sendMouse(QEvent::MouseButtonPress, shiftedPress, Qt::LeftButton, Qt::LeftButton);
    sendMouse(QEvent::MouseMove, shiftedPress + QPointF(deltaBackToNearWritten, 0.0), Qt::NoButton,
              Qt::LeftButton);
    sendMouse(QEvent::MouseButtonRelease, shiftedPress + QPointF(deltaBackToNearWritten, 0.0),
              Qt::LeftButton, Qt::NoButton);
    REQUIRE(loaded.laidOut());
    axis.setSequence(doc.sequence(), doc.sequenceSong());
    CHECK(doc.song()
              ->track(0)
              .staff(0)
              .measure(0)
              .voices[0]
              .beats[0]
              .notes[0]
              .effects.timing.startOffset == 0);

    // Multi-select both bars, then drag RightEdge in Played mode -> ONE compound undo step.
    repaintLane();
    REQUIRE(lane.bars().size() == 2);
    doc.selectRollNote(0, 0, 0, 0, 0, 0, false, false);
    doc.selectRollNote(0, 0, 0, 0, 1, 0, false, true);
    REQUIRE(doc.rollSelectionCount() == 2);

    const NoteBar selBar1 = lane.bars()[1];
    const QPointF rightEdge1(
        static_cast<double>(selBar1.x) + static_cast<double>(selBar1.width) - 1.5, bar1Y);
    sendMouse(QEvent::MouseButtonPress, rightEdge1, Qt::LeftButton, Qt::LeftButton);
    sendMouse(QEvent::MouseMove, rightEdge1 + QPointF(-20.0, 0.0), Qt::NoButton, Qt::LeftButton);
    sendMouse(QEvent::MouseButtonRelease, rightEdge1 + QPointF(-20.0, 0.0), Qt::LeftButton,
              Qt::NoButton);
    REQUIRE(loaded.laidOut());
    axis.setSequence(doc.sequence(), doc.sequenceSong());
    const NoteTiming len0 =
        doc.song()->track(0).staff(0).measure(0).voices[0].beats[0].notes[0].effects.timing;
    const NoteTiming len1 =
        doc.song()->track(0).staff(0).measure(0).voices[0].beats[1].notes[0].effects.timing;
    CHECK(len0.hasPlayedLength());
    CHECK(len1.hasPlayedLength());
    CHECK(len0.playedLength < 480);
    CHECK(len1.playedLength < 480);

    // Single undo reverts both bars' playedLength together.
    doc.undo();
    REQUIRE(loaded.laidOut());
    axis.setSequence(doc.sequence(), doc.sequenceSong());
    CHECK_FALSE(doc.song()
                    ->track(0)
                    .staff(0)
                    .measure(0)
                    .voices[0]
                    .beats[0]
                    .notes[0]
                    .effects.timing.hasPlayedLength());
    CHECK_FALSE(doc.song()
                    ->track(0)
                    .staff(0)
                    .measure(0)
                    .voices[0]
                    .beats[1]
                    .notes[0]
                    .effects.timing.hasPlayedLength());

    // Keyboard nudging in Played mode: moveSelectionByGrid(+1) -> +30 ticks,
    // resizeSelectionByGrid(-1) -> -30 ticks from written 480 -> 450 ticks.
    doc.selectRollNote(0, 0, 0, 0, 0, 0, false, false);
    doc.selectRollNote(0, 0, 0, 0, 1, 0, false, true);
    REQUIRE(doc.rollSelectionCount() == 2);
    lane.moveSelectionByGrid(1);
    REQUIRE(loaded.laidOut());
    axis.setSequence(doc.sequence(), doc.sequenceSong());
    CHECK(doc.song()
              ->track(0)
              .staff(0)
              .measure(0)
              .voices[0]
              .beats[0]
              .notes[0]
              .effects.timing.startOffset == 30);
    CHECK(doc.song()
              ->track(0)
              .staff(0)
              .measure(0)
              .voices[0]
              .beats[1]
              .notes[0]
              .effects.timing.startOffset == 30);

    lane.resizeSelectionByGrid(-1);
    REQUIRE(loaded.laidOut());
    axis.setSequence(doc.sequence(), doc.sequenceSong());
    CHECK(doc.song()
              ->track(0)
              .staff(0)
              .measure(0)
              .voices[0]
              .beats[0]
              .notes[0]
              .effects.timing.playedLength == 450);
    CHECK(doc.song()
              ->track(0)
              .staff(0)
              .measure(0)
              .voices[0]
              .beats[1]
              .notes[0]
              .effects.timing.playedLength == 450);

    // A note its player strikes is not drawn where it is written; it is left where it is
    // dropped, and what the hand sets is where it is from then on (ADR-0513).
    doc.undo();
    doc.undo();
    doc.setHumanTouch(0, true);
    REQUIRE(loaded.laidOut());
    axis.setSequence(doc.sequence(), doc.sequenceSong());
    repaintLane();
    const NoteBar byHand = lane.bars()[1];
    REQUIRE(byHand.beat == 1);
    REQUIRE_FALSE(byHand.hasCustomTiming());
    CHECK(byHand.x != byHand.writtenX);
    const QPointF grabbed(static_cast<double>(byHand.x) + 20.0, bar1Y);
    const QPointF dropped = grabbed + QPointF(18.0, 0.0);
    sendMouse(QEvent::MouseButtonPress, grabbed, Qt::LeftButton, Qt::LeftButton);
    sendMouse(QEvent::MouseMove, dropped, Qt::NoButton, Qt::LeftButton);
    sendMouse(QEvent::MouseButtonRelease, dropped, Qt::LeftButton, Qt::NoButton);
    REQUIRE(loaded.laidOut());
    axis.setSequence(doc.sequence(), doc.sequenceSong());
    repaintLane();
    CHECK(static_cast<double>(lane.bars()[1].x) ==
          Approx(static_cast<double>(byHand.x) + 18.0).margin(0.2));

    // Its length counts from where it is struck too.
    doc.undo();
    REQUIRE(loaded.laidOut());
    axis.setSequence(doc.sequence(), doc.sequenceSong());
    repaintLane();
    const NoteBar whole = lane.bars()[1];
    const QPointF edge(static_cast<double>(whole.x) + static_cast<double>(whole.width) - 1.5,
                       bar1Y);
    sendMouse(QEvent::MouseButtonPress, edge, Qt::LeftButton, Qt::LeftButton);
    sendMouse(QEvent::MouseMove, edge + QPointF(-20.0, 0.0), Qt::NoButton, Qt::LeftButton);
    sendMouse(QEvent::MouseButtonRelease, edge + QPointF(-20.0, 0.0), Qt::LeftButton, Qt::NoButton);
    REQUIRE(loaded.laidOut());
    axis.setSequence(doc.sequence(), doc.sequenceSong());
    repaintLane();
    REQUIRE(lane.bars()[1].timingOverride.hasPlayedLength());
    CHECK(static_cast<double>(lane.bars()[1].width) ==
          Approx(static_cast<double>(whole.width) - 20.0).margin(0.2));
    doc.undo();

    // So is a string of a chord that is rolled, or strummed, over it.
    doc.addRollNoteAt(0, 0, 1, 0, 0, 1, 57);
    doc.addRollNoteAt(0, 0, 1, 0, 0, 1, 60);
    doc.caretToNote(0, 0, 1, 0, 0, 2);
    for (const int ticks : {240, 0}) {
        CAPTURE(ticks);
        if (ticks > 0) {
            putSymbol(doc, "arpeggio", "up");
            ghostnote::app::SymbolPanel panel;
            panel.setDocument(&doc);
            panel.setSpread(QStringLiteral("arpeggio"), ticks, 0);
        } else {
            putSymbol(doc, "strum", "down");
        }
        REQUIRE(loaded.laidOut());
        axis.setSequence(doc.sequence(), doc.sequenceSong());
        repaintLane();
        const auto last = [&lane] { // the highest note, which comes last
            return *std::ranges::max_element(lane.bars(), {}, &NoteBar::key);
        };
        const NoteBar rolled = last();
        REQUIRE(rolled.key == 60);
        const QPointF held(static_cast<double>(rolled.x) + 4.0, // not by its end
                           (static_cast<double>(rolled.row) + 0.5) * lane.rowHeight() -
                               lane.scrollY());
        sendMouse(QEvent::MouseButtonPress, held, Qt::LeftButton, Qt::LeftButton);
        sendMouse(QEvent::MouseMove, held + QPointF(18.0, 0.0), Qt::NoButton, Qt::LeftButton);
        sendMouse(QEvent::MouseButtonRelease, held + QPointF(18.0, 0.0), Qt::LeftButton,
                  Qt::NoButton);
        REQUIRE(loaded.laidOut());
        axis.setSequence(doc.sequence(), doc.sequenceSong());
        repaintLane();
        CHECK(last().timingOverride.hasStartOffset());
        CHECK(static_cast<double>(last().x) ==
              Approx(static_cast<double>(rolled.x) + 18.0).margin(0.2));
        for (int step = ticks > 0 ? 3 : 2; step > 0; --step) {
            doc.undo();
        }
    }

    // Switching back to Written mode restores Written-mode moveSelectionByGrid behavior.
    lane.setPlayedMode(false);
    CHECK_FALSE(lane.playedMode());
    const int beat1KeyBefore =
        doc.song()->track(0).staff(0).measure(0).voices[0].beats[1].notes[0].pitch.midiNumber();
    doc.selectRollNote(0, 0, 0, 0, 1, 0, false, false);
    lane.moveSelectionByGrid(1);
    REQUIRE(loaded.laidOut());
    CHECK(doc.song()->track(0).staff(0).measure(0).voices[0].beats[1].isRest());
    CHECK(doc.song()->track(0).staff(0).measure(0).voices[0].beats[2].notes[0].pitch.midiNumber() ==
          beat1KeyBefore);
}

TEST_CASE("NotesLaneView reads the notes a sequence plays in the song it was built from",
          "[app][lower]") {
    // After an edit that changes the sound, the sequence that plays it is
    // built on a worker (ADR-0111). Until the axis has it, the lane draws the
    // sequence the axis holds with the song that sequence was built from: a
    // played note's fret is never looked up in the newer song.
    SongToEdit loaded("new");
    ScoreDocument& doc = loaded.score;
    const auto typedAt = ghostnote::core::EditSession::Clock::now();
    doc.typeDigit(3, typedAt);
    REQUIRE(loaded.laidOut());

    QQuickWindow window;
    TimeAxis axis; // handed no sequence but this one, as before a worker delivers
    axis.setSequence(doc.sequence(), doc.sequenceSong());
    axis.setWidth(500.0);
    axis.showWholeSong();
    NotesLaneView lane(window.contentItem());
    lane.setSize(QSizeF(500.0, 180.0));
    lane.setAxis(&axis);
    lane.setDocument(&doc);

    const auto fretPlayedFirst = [&lane] {
        QImage image(500, 180, QImage::Format_ARGB32_Premultiplied);
        {
            QPainter painter(&image);
            lane.paint(&painter);
        }
        const auto bar = std::ranges::find_if(lane.bars(), [](const NoteBar& b) {
            return !b.ghost && b.measure == 0 && b.beat == 0;
        });
        return bar != lane.bars().end() ? bar->fret : -2;
    };
    REQUIRE(fretPlayedFirst() == 3);

    // Fret 5 instead, typed long after the 3 so that it is no second digit.
    doc.typeDigit(5, typedAt + std::chrono::seconds(10));
    REQUIRE(loaded.laidOut());
    REQUIRE(doc.sequenceSong() != axis.song());
    CHECK(fretPlayedFirst() == 3);

    axis.setSequence(doc.sequence(), doc.sequenceSong());
    CHECK(fretPlayedFirst() == 5);
}

TEST_CASE("notesLaneSnapStep and notesLaneCellAt adapt to tuplets and compound meters",
          "[app][lower]") {
    using ghostnote::core::Fraction;
    using ghostnote::core::MeasureRepeat;

    const auto makeGuitarSong = [](std::size_t measures) {
        Song song;
        song.addTrack(Track("Guitar", Instrument{.name = "Guitar", .kind = InstrumentKind::Fretted},
                            {Staff(Clef::Treble8vb, Tuning::preset("guitar"))}));
        song.appendMeasures(measures);
        return song;
    };

    SECTION("out-of-range measure returns empty step") {
        const Song song = makeGuitarSong(1);
        const Sequence seq(song);
        const TimeWindow win{.start = 0.0, .pixelsPerSecond = 120.0, .width = 800.0};
        CHECK(notesLaneSnapStep(PlayedTime(seq, song, win), 5) == Fraction{});
    }

    SECTION("all-triplet measure adapts across zoom levels without falling to 1/8") {
        Song song = makeGuitarSong(2); // 4/4 at 120 BPM => 2.0s per measure (0.5s per quarter)
        const Staff& staff = song.track(0).staff(0);
        auto& m0 = song.track(0).staff(0).measure(0).voices[0];
        for (int i = 0; i < 12; ++i) {
            Beat b;
            b.duration = Duration(NoteValue::Eighth, 0, Tuplet(3, 2));
            b.notes.push_back(staff.frettedNote(1, i % 5));
            m0.beats.push_back(b);
        }
        // Measure 1 repeats measure 0.
        song.track(0).staff(0).measure(1).repeat = MeasureRepeat::One;

        const Sequence seq(song);
        const std::vector<PitchRow> rows = notesLaneRows(seq, song, 0, KeySignature{}, false);
        const auto it = std::ranges::find(rows, 64, &PitchRow::key);
        REQUIRE(it != rows.end());
        const double rowY = (static_cast<double>(it - rows.begin()) + 0.5) * 10.0;

        // Coarse zoom: 1/4 = 48 px (1/12 = 16 px < 24 px) -> stays on 1/4, never 1/8.
        const TimeWindow coarse{.start = 0.0, .pixelsPerSecond = 96.0, .width = 800.0};
        CHECK(notesLaneSnapStep(PlayedTime(seq, song, coarse), 0) == Fraction(1, 4));

        // Medium zoom: 1/4 = 72 px (1/12 = 24 px >= 24 px, 1/24 = 12 px) -> 1/12.
        const TimeWindow medium{.start = 0.0, .pixelsPerSecond = 144.0, .width = 800.0};
        const PlayedTime medTime(seq, song, medium);
        CHECK(notesLaneSnapStep(medTime, 0) == Fraction(1, 12));

        // Second triplet starts at 1/12 measure = 24 px; click inside [24, 48) -> 1/12.
        const auto cell1 = notesLaneCellAt(medTime, rows, 10.0, 0.0, 30.0, rowY, 0, 0);
        REQUIRE(cell1.has_value());
        CHECK(cell1->measure == 0);
        CHECK(cell1->step == Fraction(1, 12));
        CHECK(cell1->offset == Fraction(1, 12));

        // Third triplet in measure 1 (repeat of measure 0, starts at x = 288 px).
        const auto repCell = notesLaneCellAt(medTime, rows, 10.0, 0.0, 288.0 + 52.0, rowY, 0, 0);
        REQUIRE(repCell.has_value());
        CHECK(repCell->measure == 0);
        CHECK(repCell->step == Fraction(1, 12));
        CHECK(repCell->offset == Fraction(1, 6));

        // Fine zoom: 1/4 = 144 px (1/24 = 24 px) -> 1/24, and ultra-fine caps at 1/24.
        const TimeWindow fine{.start = 0.0, .pixelsPerSecond = 288.0, .width = 1200.0};
        CHECK(notesLaneSnapStep(PlayedTime(seq, song, fine), 0) == Fraction(1, 24));
        const TimeWindow ultra{.start = 0.0, .pixelsPerSecond = 600.0, .width = 2000.0};
        CHECK(notesLaneSnapStep(PlayedTime(seq, song, ultra), 0) == Fraction(1, 24));
    }

    SECTION("quarter triplets (3:2 over half note = 1/6) and quintuplets (5:4 = 1/20)") {
        Song song = makeGuitarSong(2);
        const Staff& staff = song.track(0).staff(0);
        // Measure 0: three quarter-note triplets (1/6 each = 1/2) + straight half.
        auto& m0 = song.track(0).staff(0).measure(0).voices[0];
        for (int i = 0; i < 3; ++i) {
            Beat b;
            b.duration = Duration(NoteValue::Quarter, 0, Tuplet(3, 2));
            b.notes.push_back(staff.frettedNote(1, i));
            m0.beats.push_back(b);
        }
        Beat half;
        half.duration = Duration(NoteValue::Half);
        half.notes.push_back(staff.frettedNote(1, 5));
        m0.beats.push_back(half);

        // Measure 1: five sixteenth quintuplets (1/20 each = 1/4) + three straight quarters.
        auto& m1 = song.track(0).staff(0).measure(1).voices[0];
        for (int i = 0; i < 5; ++i) {
            Beat b;
            b.duration = Duration(NoteValue::Sixteenth, 0, Tuplet(5, 4));
            b.notes.push_back(staff.frettedNote(1, i));
            m1.beats.push_back(b);
        }
        for (int i = 0; i < 3; ++i) {
            Beat q;
            q.duration = Duration(NoteValue::Quarter);
            q.notes.push_back(staff.frettedNote(1, 0));
            m1.beats.push_back(q);
        }

        const Sequence seq(song);
        const std::vector<PitchRow> rows = notesLaneRows(seq, song, 0, KeySignature{}, false);
        const auto it = std::ranges::find(rows, 64, &PitchRow::key);
        REQUIRE(it != rows.end());
        const double rowY = (static_cast<double>(it - rows.begin()) + 0.5) * 10.0;

        // 1 measure = 2.0s; at 100 px/s => 200 px/measure => 1/6 = 33.3 px (>= 24), 1/12 = 16.7 px.
        const TimeWindow qTripletWin{.start = 0.0, .pixelsPerSecond = 100.0, .width = 600.0};
        const PlayedTime qTime(seq, song, qTripletWin);
        CHECK(notesLaneSnapStep(qTime, 0) == Fraction(1, 6));
        const auto qCell = notesLaneCellAt(qTime, rows, 10.0, 0.0, 40.0, rowY, 0, 0);
        REQUIRE(qCell.has_value());
        CHECK(qCell->step == Fraction(1, 6));
        CHECK(qCell->offset == Fraction(1, 6));

        // Quintuplet zoom: 1/4 = 120 px => 1/20 = 24 px (>= 24 px) -> 1/20!
        const TimeWindow quintWin{.start = 2.0, .pixelsPerSecond = 240.0, .width = 600.0};
        const PlayedTime quintTime(seq, song, quintWin);
        CHECK(notesLaneSnapStep(quintTime, 1) == Fraction(1, 20));
        // Inside measure 1 beat 0, x = 28 px (inside [24, 48) -> offset 1/20).
        const auto pCell = notesLaneCellAt(quintTime, rows, 10.0, 0.0, 28.0, rowY, 0, 0);
        REQUIRE(pCell.has_value());
        CHECK(pCell->measure == 1);
        CHECK(pCell->step == Fraction(1, 20));
        CHECK(pCell->offset == Fraction(1, 20));

        // Straight region of measure 1 (beat 1 starts at x = 120 px): step = 1/16 (30 px >= 24).
        const auto sCell = notesLaneCellAt(quintTime, rows, 10.0, 0.0, 155.0, rowY, 0, 0);
        REQUIRE(sCell.has_value());
        CHECK(sCell->measure == 1);
        CHECK(sCell->step == Fraction(1, 16));
        CHECK(sCell->offset == Fraction(5, 16));
    }

    SECTION("mixed straight and triplet beats + incomplete tuplet + compound 6/8") {
        Song song = makeGuitarSong(3);
        const Staff& staff = song.track(0).staff(0);

        // Measure 0 (4/4): beat 0 straight quarter, beat 1 eighth triplets, beat 2..3 straight.
        auto& m0 = song.track(0).staff(0).measure(0).voices[0];
        Beat q0;
        q0.duration = Duration(NoteValue::Quarter);
        q0.notes.push_back(staff.frettedNote(1, 0));
        m0.beats.push_back(q0);
        for (int i = 0; i < 3; ++i) {
            Beat t;
            t.duration = Duration(NoteValue::Eighth, 0, Tuplet(3, 2));
            t.notes.push_back(staff.frettedNote(1, i));
            m0.beats.push_back(t);
        }
        Beat h;
        h.duration = Duration(NoteValue::Half);
        h.notes.push_back(staff.frettedNote(1, 0));
        m0.beats.push_back(h);

        // Measure 1 (4/4): incomplete triplet (only 1 eighth-triplet beat entered at offset 0).
        auto& m1 = song.track(0).staff(0).measure(1).voices[0];
        Beat inc;
        inc.duration = Duration(NoteValue::Eighth, 0, Tuplet(3, 2));
        inc.notes.push_back(staff.frettedNote(1, 0));
        m1.beats.push_back(inc);

        // Measure 2 (6/8): straight compound time -> 3/8 (1.5s at 120 BPM) -> 1/8 -> 1/16.
        song.measureHeader(2).timeSignature = TimeSignature(6, 8);
        auto& m2 = song.track(0).staff(0).measure(2).voices[0];
        Beat e68;
        e68.duration = Duration(NoteValue::Eighth);
        e68.notes.push_back(staff.frettedNote(1, 0));
        m2.beats.push_back(e68);

        const Sequence seq(song);
        const std::vector<PitchRow> rows = notesLaneRows(seq, song, 0, KeySignature{}, false);
        const auto it = std::ranges::find(rows, 64, &PitchRow::key);
        REQUIRE(it != rows.end());
        const double rowY = (static_cast<double>(it - rows.begin()) + 0.5) * 10.0;

        // 1/4 = 72 px (144 px/s): straight = 1/8 (36 px), triplet = 1/12 (24 px).
        const TimeWindow mixedWin{.start = 0.0, .pixelsPerSecond = 144.0, .width = 1200.0};
        const PlayedTime mixedTime(seq, song, mixedWin);

        // Beat 0 [0, 72 px): straight -> 1/8 at x = 40 px.
        const auto straightCell = notesLaneCellAt(mixedTime, rows, 10.0, 0.0, 40.0, rowY, 0, 0);
        REQUIRE(straightCell.has_value());
        CHECK(straightCell->step == Fraction(1, 8));
        CHECK(straightCell->offset == Fraction(1, 8));

        // Beat 1 [72, 144 px): triplet -> 1/12 at x = 100 px (28 px into beat -> second triplet).
        const auto tripCell = notesLaneCellAt(mixedTime, rows, 10.0, 0.0, 100.0, rowY, 0, 0);
        REQUIRE(tripCell.has_value());
        CHECK(tripCell->step == Fraction(1, 12));
        CHECK(tripCell->offset == Fraction(1, 4) + Fraction(1, 12));

        // Measure 1 (starts at 2.0s = 288 px): incomplete triplet still snaps on 1/12 in beat 0.
        const auto incCell = notesLaneCellAt(mixedTime, rows, 10.0, 0.0, 288.0 + 50.0, rowY, 0, 0);
        REQUIRE(incCell.has_value());
        CHECK(incCell->measure == 1);
        CHECK(incCell->step == Fraction(1, 12));
        CHECK(incCell->offset == Fraction(1, 6));

        // Measure 2 (6/8, length = 1.5s): at 100 px/s -> 1/8 = 25 px (>= 24 px), 1/16 = 12.5 px.
        const TimeWindow win68Med{.start = 4.0, .pixelsPerSecond = 100.0, .width = 400.0};
        CHECK(notesLaneSnapStep(PlayedTime(seq, song, win68Med), 2) == Fraction(1, 8));
        const TimeWindow win68Coarse{.start = 4.0, .pixelsPerSecond = 60.0, .width = 400.0};
        CHECK(notesLaneSnapStep(PlayedTime(seq, song, win68Coarse), 2) == Fraction(3, 8));
        const TimeWindow win68Fine{.start = 4.0, .pixelsPerSecond = 200.0, .width = 400.0};
        CHECK(notesLaneSnapStep(PlayedTime(seq, song, win68Fine), 2) == Fraction(1, 16));
    }

    SECTION("multi-voice tuplet detection and track-scoped vs song-wide snap step") {
        Song song = makeGuitarSong(1);
        song.addTrack(Track("Bass", Instrument{.name = "Bass", .kind = InstrumentKind::Fretted},
                            {Staff(Clef::Bass, Tuning::preset("bass"))}));
        const Staff& guitar = song.track(0).staff(0);
        const Staff& bass = song.track(1).staff(0);

        // Track 0 voice 0: straight whole note; voice 1: eighth triplets in beat 0.
        Beat w;
        w.duration = Duration(NoteValue::Whole);
        w.notes.push_back(guitar.frettedNote(1, 0));
        song.track(0).staff(0).measure(0).voices[0].beats.push_back(w);
        for (int i = 0; i < 3; ++i) {
            Beat t;
            t.duration = Duration(NoteValue::Eighth, 0, Tuplet(3, 2));
            t.notes.push_back(guitar.frettedNote(2, i));
            song.track(0).staff(0).measure(0).voices[1].beats.push_back(t);
        }

        // Track 1: straight quarters only.
        for (int i = 0; i < 4; ++i) {
            Beat q;
            q.duration = Duration(NoteValue::Quarter);
            q.notes.push_back(bass.frettedNote(1, i));
            song.track(1).staff(0).measure(0).voices[0].beats.push_back(q);
        }

        const Sequence seq(song);
        const TimeWindow win{.start = 0.0, .pixelsPerSecond = 144.0, .width = 400.0};
        const PlayedTime played(seq, song, win);

        // Track 0 sees its voice 1 triplets -> 1/12; Track 1 stays straight -> 1/8; song-wide ->
        // 1/12.
        CHECK(notesLaneSnapStep(played, 0, 0, 0) == Fraction(1, 12));
        CHECK(notesLaneSnapStep(played, 0, 1, 0) == Fraction(1, 8));
        CHECK(notesLaneSnapStep(played, 0) == Fraction(1, 12));
    }
}

namespace {

/// A guitar's first measure with an E3 on string 5, fret 7, and the lane that
/// shows it by strings, all in view.
struct GuitarLane {
    SongToEdit loaded{"new"};
    ScoreDocument& doc = loaded.score;
    QQuickWindow window;
    TimeAxis axis;
    NotesLaneView lane{window.contentItem()};

    GuitarLane() {
        doc.addRollNoteAt(0, 0, 0, 0, 0, 1, 52, 4, 5);
        REQUIRE(loaded.laidOut());
        axis.setSequence(doc.sequence(), doc.sequenceSong());
        axis.setWidth(960.0);
        axis.showWholeSong();
        lane.setSize(QSizeF(960.0, 240.0));
        lane.setTrackHues({QVariant::fromValue(QColor(0x17, 0x8f, 0x86))});
        lane.setSurface(QColor(Qt::white));
        lane.setProperty("guitar", true);
        lane.setProperty("byStrings", true);
        lane.setAxis(&axis);
        lane.setDocument(&doc);
        lane.setVisible(true);
        doc.clearRollSelection();
        paint();
    }
    QImage paint() {
        QImage image(960, 240, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::white);
        QPainter painter(&image);
        lane.paint(&painter);
        return image;
    }
    /// After an edit: the song laid out, played by the axis and drawn.
    void follow() {
        REQUIRE(loaded.laidOut());
        axis.setSequence(doc.sequence(), doc.sequenceSong());
        paint();
    }
    void mouse(QEvent::Type type, const QPointF& at) {
        const bool press = type == QEvent::MouseButtonPress;
        const bool release = type == QEvent::MouseButtonRelease;
        QMouseEvent event(type, at, at, press || release ? Qt::LeftButton : Qt::NoButton,
                          release ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&lane, &event);
    }
    [[nodiscard]] double middle(int row) const {
        return (row + 0.5) * lane.rowHeight() - lane.scrollY();
    }
    [[nodiscard]] ghostnote::core::Note note() const {
        for (const auto& beat : doc.song()->track(0).staff(0).measure(0).voices[0].beats) {
            if (!beat.notes.empty()) {
                return beat.notes.front();
            }
        }
        return {};
    }
};

} // namespace

TEST_CASE("Notes lane by strings: a row for each, and a drag changes the string, not the pitch",
          "[app][lower]") {
    using ghostnote::core::FretPosition;
    GuitarLane view;
    NotesLaneView& lane = view.lane;
    view.paint();
    CHECK(lane.fretted());
    REQUIRE(lane.showsStrings());
    REQUIRE(lane.rows().size() == 6);
    REQUIRE(lane.bars().size() == 1);
    const NoteBar bar = lane.bars().front();
    CHECK(bar.row == 4);
    REQUIRE(view.note().position == FretPosition{.string = 5, .fret = 7});

    const QPointF from(static_cast<double>(bar.x) + 4.0, view.middle(4));
    const QPointF to(from.x(), view.middle(3));
    view.mouse(QEvent::MouseButtonPress, from);
    view.mouse(QEvent::MouseMove, to);
    view.mouse(QEvent::MouseButtonRelease, to);
    view.follow();
    CHECK(view.note().position == FretPosition{.string = 4, .fret = 2});
    CHECK(view.note().pitch.midiNumber() == 52);

    // Where no string plays it, it stays.
    const QPointF up(from.x(), view.middle(0));
    view.mouse(QEvent::MouseButtonPress, to);
    view.mouse(QEvent::MouseMove, up);
    view.mouse(QEvent::MouseButtonRelease, up);
    view.follow();
    CHECK(view.note().position == FretPosition{.string = 4, .fret = 2});
}

TEST_CASE("Notes lane by strings: a click writes on the string pointed at, by the tuning there",
          "[app][lower]") {
    using ghostnote::core::FretPosition;
    GuitarLane view;
    const auto notesOf = [&view](std::size_t measure) {
        std::vector<FretPosition> found;
        for (const auto& beat :
             view.doc.song()->track(0).staff(0).measure(measure).voices[0].beats) {
            for (const auto& note : beat.notes) {
                found.push_back(note.position.value_or(FretPosition{}));
            }
        }
        return found;
    };
    const auto click = [&view](const QPointF& at) {
        view.doc.clearRollSelection();
        view.mouse(QEvent::MouseButtonPress, at);
        view.mouse(QEvent::MouseButtonRelease, at);
        view.follow();
    };
    REQUIRE(view.lane.setProperty("clickWrites", true));
    REQUIRE(view.axis.sequence()->measures().size() >= 2);
    const double next = view.axis.sequence()->measures()[1].start;
    const double second = 960.0 / view.axis.span();

    // Beside a short note, in the room it leaves of its own beat: that note is
    // there already, and no other is written.
    view.lane.setProperty("gridDenominator", 4);
    const std::pair shorter{ghostnote::core::RollNoteRef{},
                            ghostnote::core::NoteTiming{.playedLength = 240}};
    view.doc.applyRollTimings({&shorter, 1}, QStringLiteral("Change note timing"));
    view.follow();
    REQUIRE(view.lane.bars().size() == 1);
    const NoteBar bar = view.lane.bars().front();
    click({static_cast<double>(bar.x + bar.width) + 0.2 * second, view.middle(4)});
    CHECK(notesOf(0) == std::vector<FretPosition>{{.string = 5, .fret = 7}});

    // The sixth string a tone lower from the second measure on, the caret before it.
    view.doc.caretToNote(0, 0, 1, 0, 0, 6);
    view.doc.setCaretTuning(QStringLiteral("D2 A2 D3 G3 B3 E4"), false);
    view.follow();
    CHECK(view.lane.openKeys().back() == 38);
    view.doc.caretToNote(0, 0, 0, 0, 0, 6);
    view.paint();
    CHECK(view.lane.openKeys().back() == 40);
    click({(next + 0.05) * second, view.middle(5)});
    CHECK(notesOf(1) == std::vector<FretPosition>{{.string = 6, .fret = 0}});
}

TEST_CASE("Notes lane: with the whole song in view a note still shows, and so does its choice",
          "[app][lower]") {
    GuitarLane view;
    view.lane.setProperty("guitar", false); // in the colour of its track
    view.lane.setAccent(QColor(Qt::red));
    while (view.axis.pixelsPerSecond() > TimeAxis::kMinPixelsPerSecond) {
        view.axis.zoomOut();
    }
    const auto count = [&view](const QColor& colour) {
        const QImage image = view.paint();
        int found = 0;
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                found += image.pixelColor(x, y) == colour ? 1 : 0;
            }
        }
        return found;
    };
    view.doc.caretToNote(0, 0, 1, 0, 0, 5); // the caret marks its note too
    REQUIRE(count(QColor(0x17, 0x8f, 0x86)) > 0);
    REQUIRE(view.lane.bars().size() == 1);
    CHECK(view.lane.bars().front().width < 4.0F);
    CHECK(count(QColor(Qt::red)) == 0);
    view.doc.selectRollNote(0, 0, 0, 0, 0, 0, false, false);
    CHECK(count(QColor(0x17, 0x8f, 0x86)) > 0);
    CHECK(count(QColor(Qt::red)) > 0);
}

TEST_CASE("Notes lane: the bend of a note a pixel or two wide is not drawn", "[app][lower]") {
    GuitarLane view;
    const auto ref = view.lane.bars().front().ref();
    const auto painted = [&](const BendCurve& curve) {
        view.doc.setNoteBend(ref, curve);
        view.doc.clearRollSelection();
        view.follow();
        return view.paint();
    };
    CHECK(painted(BendCurve::bend(400)) != painted(BendCurve{})); // wide enough
    while (view.axis.pixelsPerSecond() > TimeAxis::kMinPixelsPerSecond) {
        view.axis.zoomOut();
    }
    CHECK(painted(BendCurve::bend(400)) == painted(BendCurve{}));
}

TEST_CASE("Notes lane: a drag ends when the song changes under it", "[app][lower]") {
    GuitarLane view;
    const QPointF from(static_cast<double>(view.lane.bars().front().x) + 4.0, view.middle(4));
    const QPointF to(from.x(), view.middle(3));
    view.mouse(QEvent::MouseButtonPress, from);
    view.mouse(QEvent::MouseMove, to);
    view.doc.addRollNoteAt(0, 0, 1, 0, 0, 1, 60, 4, 0);
    const auto after = view.doc.undoName();
    view.mouse(QEvent::MouseButtonRelease, to);
    view.follow();
    CHECK(view.doc.undoName() == after);
    CHECK(view.note().position == ghostnote::core::FretPosition{.string = 5, .fret = 7});
}

TEST_CASE("Notes lane: a drag ends when another song is shown", "[app][lower]") {
    GuitarLane view;
    GuitarLane other;
    const auto before = other.note();
    const auto name = other.doc.undoName();
    const QPointF from(static_cast<double>(view.lane.bars().front().x) + 4.0, view.middle(4));
    const QPointF to(from.x(), view.middle(3));
    view.mouse(QEvent::MouseButtonPress, from);
    view.mouse(QEvent::MouseMove, to);
    view.lane.setDocument(&other.doc);
    view.mouse(QEvent::MouseButtonRelease, to);
    CHECK(other.doc.undoName() == name);
    CHECK(other.note() == before);
}

TEST_CASE("Notes lane: a string looked at alone is forgotten with its song or track",
          "[app][lower]") {
    GuitarLane view;
    GuitarLane other;
    ScoreDocument& doc = view.doc;
    NotesLaneView& lane = view.lane;
    const auto solo = [&lane] {
        return lane.property("soloString").toInt();
    };
    int looked = 0;
    QObject::connect(&lane, &NotesLaneView::stringsLooked, [&looked] { ++looked; });

    // Another song at the same track.
    lane.setProperty("soloString", 5);
    lane.setProperty("pointedString", 5);
    looked = 0;
    lane.setDocument(&other.doc);
    CHECK(solo() == 0);
    CHECK(lane.property("pointedString").toInt() == 0);
    CHECK(looked == 1);
    lane.setDocument(&doc);

    // Its own track, whatever its place and whatever is written on it.
    doc.addTrack(QStringLiteral("electric-guitar"));
    doc.addTrack(QStringLiteral("electric-guitar"));
    doc.setCaretTrack(1);
    lane.setProperty("soloString", 5);
    doc.addRollNoteAt(1, 0, 0, 0, 0, 1, 52, 4, 5);
    doc.removeTrack(0);
    REQUIRE(doc.caretTrack() == 0);
    CHECK(solo() == 5);

    // The track that takes its place starts with all its strings.
    doc.removeTrack(0);
    REQUIRE(doc.caretTrack() == 0);
    CHECK(solo() == 0);
}

TEST_CASE("Notes lane: the strum turns round while its note stays selected", "[app][lower]") {
    using ghostnote::core::Strum;
    GuitarLane view;
    const auto strum = [&view] {
        return view.doc.song()->track(0).staff(0).measure(0).voices[0].beats[0].effects.strum;
    };
    view.doc.selectRollNote(0, 0, 0, 0, 0, 0, false, false);
    for (const Strum next : {Strum::Down, Strum::Up, Strum::None}) {
        view.lane.turnStrum();
        CHECK(strum() == next);
        CHECK(view.doc.rollSelectionCount() == 1);
    }
}

TEST_CASE("Notes lane: the note selected says where else it can be played", "[app][lower]") {
    using ghostnote::core::FretPosition;
    GuitarLane view;
    view.doc.selectRollNote(0, 0, 0, 0, 0, 0, false, false);
    const QVariantMap told = view.lane.chosenNotes();
    CHECK(told.value(QStringLiteral("string")).toInt() == 5);
    CHECK(told.value(QStringLiteral("fret")).toInt() == 7);
    CHECK_FALSE(told.value(QStringLiteral("chord")).toBool());
    std::vector<std::pair<int, int>> places;
    for (const QVariant& each : told.value(QStringLiteral("places")).toList()) {
        const QVariantMap place = each.toMap();
        places.emplace_back(place.value(QStringLiteral("string")).toInt(),
                            place.value(QStringLiteral("fret")).toInt());
    }
    std::ranges::sort(places);
    CHECK(places == std::vector<std::pair<int, int>>{{4, 2}, {6, 12}});

    view.lane.playOnString(6);
    view.follow();
    CHECK(view.note().position == FretPosition{.string = 6, .fret = 12});
    CHECK(view.note().pitch.midiNumber() == 52);

    // The caret's beat is marked only while no note is selected.
    CHECK_FALSE(view.lane.isMarked(false, true));
    view.doc.clearRollSelection();
    view.paint();
    CHECK(view.lane.isMarked(false, true));

    // A fret past the end of the neck is not offered: E5 is fret 26 on string 4.
    view.doc.addRollNoteAt(0, 0, 1, 0, 0, 1, 76, 4, 1);
    view.follow();
    view.doc.selectRollNote(0, 0, 1, 0, 0, 0, false, false);
    const QVariantList high = view.lane.chosenNotes().value(QStringLiteral("places")).toList();
    CHECK(high.size() == 2); // strings 2 and 3
    CHECK(std::ranges::all_of(high, [](const QVariant& place) {
        return place.toMap().value(QStringLiteral("fret")).toInt() <= 24;
    }));
}

TEST_CASE("Notes lane: a point of a bend is dragged to another height", "[app][lower]") {
    using ghostnote::core::BendCurve;
    GuitarLane view;
    NotesLaneView& lane = view.lane;
    lane.setHeight(480.0); // rows tall enough for the curve over the bar
    view.doc.setNoteBend({.track = 0}, BendCurve({{0, 0}, {50, 200}, {100, 200}}));
    view.doc.selectRollNote(0, 0, 0, 0, 0, 0, false, false); // only then it has handles
    view.follow();
    REQUIRE(view.note().effects.bend.points().size() == 3);
    REQUIRE(lane.bars().size() == 1);

    // The handle of the middle point is over the bar, halfway along it.
    const NoteBar bar = lane.bars().front();
    const double x = static_cast<double>(bar.x + bar.width / 2.0F);
    const auto handleAt = [&](double along) -> std::optional<QPointF> {
        for (double y = 0.0; y < view.middle(4); y += 1.0) { // the highest
            const QPointF at(along, y);
            QHoverEvent hover(QEvent::HoverMove, at, at, at);
            QCoreApplication::sendEvent(&lane, &hover);
            if (lane.pointing() == QLatin1String("bend")) {
                return at;
            }
        }
        return std::nullopt;
    };
    std::optional<QPointF> handle = handleAt(x);
    REQUIRE(handle);
    view.mouse(QEvent::MouseButtonPress, *handle);
    view.mouse(QEvent::MouseMove, *handle + QPointF(0.0, 6.0));
    view.mouse(QEvent::MouseButtonRelease, *handle + QPointF(0.0, 6.0));
    view.follow();
    const auto points = view.note().effects.bend.points();
    REQUIRE(points.size() == 3);
    CHECK(points[1].cents < 200);
    CHECK(points[1].cents % 25 == 0);
    CHECK(points[2].cents == 200);             // only the one dragged
    CHECK(view.doc.rollSelectionCount() == 1); // its other points stay at hand

    const auto drag = [&](const QPointF& from, const QPointF& by) {
        view.mouse(QEvent::MouseButtonPress, from);
        view.mouse(QEvent::MouseMove, from + by);
        view.mouse(QEvent::MouseButtonRelease, from + by);
        view.follow();
        return BendCurve(view.note().effects.bend.points());
    };
    // Dragged along, one higher than a hand bends stays as high as it is.
    view.doc.setNoteBend({.track = 0}, BendCurve({{0, 0}, {50, 600}, {100, 600}}));
    view.follow();
    handle = handleAt(x);
    REQUIRE(handle);
    const BendCurve along = drag(*handle, {static_cast<double>(bar.width) * 0.2, 0.0});
    CHECK(along == BendCurve({{0, 0}, {70, 600}, {100, 600}}));

    // With no room between its neighbours, it does not move along.
    const BendCurve close({{0, 0}, {49, 0}, {50, 600}, {51, 0}, {100, 0}});
    view.doc.setNoteBend({.track = 0}, close);
    view.follow();
    handle = handleAt(x);
    REQUIRE(handle);
    CHECK(drag(*handle, {static_cast<double>(bar.width) * -0.2, 0.0}) == close);

    // The note gone, nothing is left to point at, painted again or not.
    REQUIRE(handleAt(x));
    view.doc.selectRollNote(0, 0, 0, 0, 0, 0, false, false);
    view.doc.removeRollSelection();
    REQUIRE(view.loaded.laidOut());
    view.axis.setSequence(view.doc.sequence(), view.doc.sequenceSong());
    CHECK_FALSE(handleAt(x));
}

TEST_CASE("Notes lane as a tablature: rows by strings whatever the rows of the piano roll",
          "[app][lower]") {
    GuitarLane view;
    view.lane.setProperty("byStrings", false);
    view.paint();
    CHECK_FALSE(view.lane.showsStrings());
    view.lane.setProperty("tablature", true);
    view.paint();
    CHECK(view.lane.showsStrings());
    REQUIRE(view.lane.bars().size() == 1);
    CHECK(view.lane.bars().front().fret == 7);
}

TEST_CASE("Notes lane: a digit typed is the fret of the note selected", "[app][lower]") {
    using ghostnote::core::FretPosition;
    GuitarLane view;
    const auto type = [&view](int digit) {
        QKeyEvent press(QEvent::KeyPress, Qt::Key_0 + digit, Qt::NoModifier,
                        QString::number(digit));
        QCoreApplication::sendEvent(&view.lane, &press);
    };
    type(3);
    CHECK(view.note().position == FretPosition{.string = 5, .fret = 7}); // none selected

    view.doc.selectRollNote(0, 0, 0, 0, 0, 0, false, false);
    type(3);
    view.follow();
    CHECK(view.note().position == FretPosition{.string = 5, .fret = 3});
    CHECK(view.note().pitch.midiNumber() == 48);
    // It stays selected, and a second digit makes one fret of the two.
    CHECK(view.doc.rollSelectionCount() == 1);
    view.doc.selectRollNote(0, 0, 0, 0, 0, 0, false, false); // the 3 is over
    type(1);
    type(2);
    view.follow();
    CHECK(view.note().position == FretPosition{.string = 5, .fret = 12});
}

TEST_CASE("Notes lane: the note to come shows in the lane beside it", "[app][lower]") {
    GuitarLane view;
    REQUIRE(view.lane.setProperty("clickWrites", true));
    NotesLaneView keys(view.window.contentItem());
    keys.setSize(QSizeF(960.0, 240.0));
    keys.setAxis(&view.axis);
    keys.setDocument(&view.doc);
    keys.setTwin(&view.lane);
    keys.setVisible(true);
    const auto drawn = [&keys] {
        QImage image(960, 240, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::white);
        QPainter painter(&image);
        keys.paint(&painter);
        return image;
    };
    const QImage before = drawn();
    const QPointF gap(600.0, view.middle(2));
    QHoverEvent hover(QEvent::HoverMove, gap, gap, gap);
    QCoreApplication::sendEvent(&view.lane, &hover);
    REQUIRE(view.lane.ghost());
    CHECK_FALSE(keys.ghost());
    CHECK(drawn() != before);
}

TEST_CASE("Notes lane: Ctrl+C and Ctrl+V copy the notes selected right after them, or at the caret",
          "[app][lower]") {
    GuitarLane view;
    const auto press = [&view](Qt::Key key) {
        QKeyEvent asked(QEvent::ShortcutOverride, key, Qt::ControlModifier);
        asked.ignore();
        QCoreApplication::sendEvent(&view.lane, &asked);
        QKeyEvent event(QEvent::KeyPress, key, Qt::ControlModifier);
        QCoreApplication::sendEvent(&view.lane, &event);
        return asked.isAccepted();
    };
    const auto starts = [&view] { // in beats
        std::vector<double> found;
        for (const NoteBar& bar : view.lane.bars()) {
            found.push_back(static_cast<double>(bar.x) * view.axis.span() / 960.0 * 2.0);
        }
        return found;
    };
    CHECK_FALSE(press(Qt::Key_C)); // none selected: the window's own, for measures
    CHECK_FALSE(view.doc.canPasteNotes());

    view.doc.selectRollNote(0, 0, 0, 0, 0, 0, false, false);
    CHECK(press(Qt::Key_C));
    CHECK(view.doc.canPasteNotes());
    CHECK(press(Qt::Key_V));
    view.follow();
    CHECK(view.doc.undoName() == ScoreDocument::tr("Paste notes"));
    CHECK(starts().size() == 2);
    CHECK(press(Qt::Key_V));
    view.follow();
    REQUIRE(starts().size() == 3); // a row of them
    CHECK(starts()[1] == Approx(1.0));
    CHECK(starts()[2] == Approx(2.0));
    // One undone is pasted again where it was, and so are both.
    for (const int pastes : {1, 2}) {
        for (int i = 0; i < pastes; ++i) {
            view.doc.undo();
        }
        view.follow();
        CHECK(starts().size() == static_cast<std::size_t>(3 - pastes));
        for (int i = 0; i < pastes; ++i) {
            CHECK(press(Qt::Key_V));
        }
        view.follow();
        REQUIRE(starts().size() == 3);
        CHECK(starts()[1] == Approx(1.0));
        CHECK(starts()[2] == Approx(2.0));
    }

    // Cut, and pasted where the caret went.
    CHECK(press(Qt::Key_X));
    view.follow();
    CHECK(starts().size() == 2);
    view.doc.caretToNote(0, 0, 1, 0, 0, 5); // an empty measure
    CHECK(press(Qt::Key_V));
    view.follow();
    REQUIRE(starts().size() == 3);
    CHECK(starts()[2] == Approx(4.0));

    view.doc.copy(); // the measure, and the notes no more
    CHECK_FALSE(view.doc.canPasteNotes());

    // The songs open share what was copied last, notes as well as measures.
    const auto clipboard = std::make_shared<ghostnote::core::Clipboard>();
    SongToEdit other{"new"};
    view.doc.shareClipboard(clipboard);
    other.score.shareClipboard(clipboard);
    view.doc.selectRollNote(0, 0, 0, 0, 0, 0, false, false);
    view.doc.copyNotes();
    REQUIRE(other.score.canPasteNotes());
    other.score.pasteNotes();
    REQUIRE(other.laidOut());
    const auto& pasted = other.score.song()->track(0).staff(0).measure(0).voices[0].beats;
    REQUIRE(pasted.front().notes.size() == 1);
    CHECK(pasted.front().notes.front().position == view.note().position);
    other.score.copy();
    CHECK_FALSE(view.doc.canPasteNotes());
}

TEST_CASE("Notes lane: a drum track has a row for each key of the kit it plays", "[app][lower]") {
    const auto key = [](int number, int stroke, const char* name) {
        return QVariant(QVariantMap{{QStringLiteral("key"), number},
                                    {QStringLiteral("stroke"), stroke},
                                    {QStringLiteral("name"), QString::fromLatin1(name)}});
    };
    const QVariantList kit{key(17, 42, "edge"), key(36, 36, ""),      key(38, 38, ""),
                           key(42, 42, ""),     key(46, 46, ""),      key(88, 0, "Bucket"),
                           key(92, 92, ""),     key(99, 92, "tip 2"), key(116, 49, "bell"),
                           key(49, 49, "")};
    SongToEdit loaded{"new"};
    ScoreDocument& doc = loaded.score;
    doc.newSong(QStringLiteral("drum-kit"));
    REQUIRE(loaded.laidOut());
    TimeAxis axis;
    axis.setSequence(doc.sequence(), doc.sequenceSong());
    axis.setWidth(960.0);
    NotesLaneView lane;
    lane.setSize(QSizeF(960.0, 240.0));
    lane.setAxis(&axis);
    lane.setDocument(&doc);
    const auto keysOf = [&lane] {
        std::vector<int> keys;
        for (const PitchRow& row : lane.rows()) {
            keys.push_back(row.key);
        }
        return keys;
    };
    const auto follow = [&] {
        REQUIRE(loaded.laidOut());
        axis.setSequence(doc.sequence(), doc.sequenceSong());
        QImage image(960, 240, QImage::Format_ARGB32_Premultiplied);
        QPainter painter(&image);
        lane.paint(&painter);
    };
    follow();
    CHECK(lane.rows().size() == ghostnote::core::drumPieces().size());
    lane.setDrumKeys(kit);
    follow();
    // From the cymbals down, the takes of a stroke after the plain one.
    CHECK(keysOf() == std::vector{49, 116, 42, 17, 92, 99, 46, 38, 36, 88});
    CHECK(lane.rows()[5].label == QStringLiteral("Half-open hi-hat: tip 2"));
    CHECK(lane.rows()[5].cymbal);
    CHECK(lane.rows().back().label == QStringLiteral("Bucket"));
    // The names have the room they need, folded or not.
    PitchHeaderView header;
    header.setNotesLane(&lane);
    const double names = header.namesWidth();
    CHECK(names > 112.0);

    const auto mouse = [&lane](QEvent::Type type, const QPointF& at) {
        const bool press = type == QEvent::MouseButtonPress;
        const bool release = type == QEvent::MouseButtonRelease;
        QMouseEvent event(type, at, at, press || release ? Qt::LeftButton : Qt::NoButton,
                          release ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&lane, &event);
    };
    const auto middle = [&lane](int row) {
        return (row + 0.5) * lane.rowHeight() - lane.scrollY();
    };
    const auto note = [&doc] {
        const auto& beats = doc.song()->track(0).staff(0).measure(0).voices[0].beats;
        return beats.empty() || beats.front().notes.empty() ? Note{} : beats.front().notes.front();
    };
    REQUIRE(lane.setProperty("clickWrites", true));
    const QPointF hat(4.0, middle(5));
    mouse(QEvent::MouseButtonPress, hat);
    mouse(QEvent::MouseButtonRelease, hat);
    follow();
    CHECK(note().pitch.midiNumber() == 99);
    CHECK(note().drumArticulation == 92);
    REQUIRE(lane.bars().size() == 1);
    CHECK(lane.bars().front().row == 5);

    // Down to the crash's bell, and up to a stroke every kit has.
    mouse(QEvent::MouseButtonPress, hat);
    mouse(QEvent::MouseMove, QPointF(4.0, middle(1)));
    mouse(QEvent::MouseButtonRelease, QPointF(4.0, middle(1)));
    follow();
    CHECK(note().pitch.midiNumber() == 116);
    CHECK(note().drumArticulation == 49);
    mouse(QEvent::MouseButtonPress, QPointF(4.0, middle(1)));
    mouse(QEvent::MouseMove, QPointF(4.0, middle(7)));
    mouse(QEvent::MouseButtonRelease, QPointF(4.0, middle(7)));
    follow();
    CHECK(note().pitch.midiNumber() == 38);
    CHECK(note().drumArticulation == 0);

    // Folded, the rows it plays; and back to every kit's pieces without one.
    lane.setFolded(true);
    follow();
    CHECK(keysOf() == std::vector{38});
    CHECK(header.namesWidth() == names);
    lane.setFolded(false);
    lane.setDrumKeys({});
    follow();
    CHECK(header.namesWidth() == 0.0);
    CHECK(lane.rows().size() == ghostnote::core::drumPieces().size());
}

TEST_CASE("Notes lane: the pedal opens the hi-hats of a kit that has it, a row for each place",
          "[app][lower]") {
    const auto key = [](int number, int stroke, const char* name, bool pedal) {
        return QVariant(QVariantMap{{QStringLiteral("key"), number},
                                    {QStringLiteral("stroke"), stroke},
                                    {QStringLiteral("name"), QString::fromLatin1(name)},
                                    {QStringLiteral("pedal"), pedal}});
    };
    const QVariantList kit{key(18, 42, "bell", true), key(23, 44, "open", false),
                           key(38, 38, "", false),    key(42, 42, "tip", true),
                           key(44, 44, "", false),    key(46, 46, "edge", true)};
    SongToEdit loaded{"new"};
    ScoreDocument& doc = loaded.score;
    doc.newSong(QStringLiteral("drum-kit"));
    REQUIRE(loaded.laidOut());
    TimeAxis axis;
    axis.setWidth(960.0);
    NotesLaneView lane;
    lane.setSize(QSizeF(960.0, 240.0));
    lane.setAxis(&axis);
    lane.setDocument(&doc);
    lane.setDrumKeys(kit);
    const auto follow = [&] {
        REQUIRE(loaded.laidOut());
        axis.setSequence(doc.sequence(), doc.sequenceSong());
        QImage image(960, 240, QImage::Format_ARGB32_Premultiplied);
        QPainter painter(&image);
        lane.paint(&painter);
    };
    follow();
    std::vector<int> keys;
    for (const PitchRow& row : lane.rows()) {
        keys.push_back(row.key);
    }
    CHECK(keys == std::vector{42, 18, 46, 44, 23, 38});
    CHECK(lane.rows()[1].label == QStringLiteral("Hi-hat: bell"));

    const auto mouse = [&lane](QEvent::Type type, const QPointF& at) {
        const bool press = type == QEvent::MouseButtonPress;
        const bool release = type == QEvent::MouseButtonRelease;
        QMouseEvent event(type, at, at, press || release ? Qt::LeftButton : Qt::NoButton,
                          release ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&lane, &event);
    };
    const auto at = [&lane](int row) {
        return QPointF(4.0, (row + 0.5) * lane.rowHeight() - lane.scrollY());
    };
    const auto drag = [&](int from, int to) {
        mouse(QEvent::MouseButtonPress, at(from));
        mouse(QEvent::MouseMove, at(to));
        mouse(QEvent::MouseButtonRelease, at(to));
        follow();
    };
    const auto note = [&doc] {
        const auto& beats = doc.song()->track(0).staff(0).measure(0).voices[0].beats;
        return beats.empty() || beats.front().notes.empty() ? Note{} : beats.front().notes.front();
    };
    REQUIRE(lane.setProperty("clickWrites", true));
    drag(2, 2); // a click on the edge's row writes a closed one
    CHECK(note().pitch.midiNumber() == 46);
    CHECK(ghostnote::core::drumId(note()) == 42);
    CHECK(note().effects.hatPedal == ghostnote::core::HatPedal{96});

    // Opened, it stays on its row; at another place of the hat it stays as open.
    const ghostnote::core::RollNoteRef first{};
    doc.moveHatOpening(first, ghostnote::app::hatOpeningFrom(70));
    follow();
    CHECK(ghostnote::core::drumId(note()) == 92);
    REQUIRE(lane.bars().size() == 1);
    CHECK(lane.bars().front().row == 2);
    drag(2, 1);
    CHECK(note().pitch.midiNumber() == 18);
    CHECK(note().effects.hatPedal == ghostnote::core::HatPedal{70});
    CHECK(lane.bars().front().row == 1);

    // On a kit without the pedal one opened on the tip is on the row of the
    // stroke it makes. Off the hat it is no hi-hat's.
    drag(1, 0);
    CHECK(note().pitch.midiNumber() == 42);
    lane.setDrumKeys({});
    follow();
    const auto rowOf = [&lane](int piece) {
        return static_cast<int>(std::ranges::find(lane.rows(), piece, &PitchRow::key) -
                                lane.rows().begin());
    };
    CHECK(lane.bars().front().row == rowOf(46));
    lane.setDrumKeys(kit);
    follow();
    drag(0, 5);
    CHECK(note() == ghostnote::core::drumNote(38));
}
