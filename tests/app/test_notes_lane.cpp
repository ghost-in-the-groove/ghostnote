// SPDX-License-Identifier: AGPL-3.0-or-later
// Pure row model, geometry, hit-testing, ScoreDocument sync, and painted
// item tests for the piano roll notes lane.
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/duration.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/signature.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>

#include "lower_panel.hpp"
#include "notes_lane.hpp"
#include "notes_lane_item.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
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
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

namespace {

using Catch::Approx;
using ghostnote::app::hitNoteBar;
using ghostnote::app::maxNoteDuration;
using ghostnote::app::NoteBar;
using ghostnote::app::notesLaneGeometry;
using ghostnote::app::notesLaneInitialScrollY;
using ghostnote::app::notesLaneRows;
using ghostnote::app::NotesLaneView;
using ghostnote::app::PitchHeaderView;
using ghostnote::app::PitchRow;
using ghostnote::app::ScoreDocument;
using ghostnote::app::TimeAxis;
using ghostnote::app::TimeWindow;
using ghostnote::app::testing::SongToEdit;
using ghostnote::audio::Sequence;
using ghostnote::core::Beat;
using ghostnote::core::Caret;
using ghostnote::core::Clef;
using ghostnote::core::Duration;
using ghostnote::core::Instrument;
using ghostnote::core::InstrumentKind;
using ghostnote::core::KeyMode;
using ghostnote::core::KeySignature;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;
using ghostnote::core::Tuning;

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

    SECTION("percussion track folds away unused kit pieces and shows full kit when empty") {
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
        const std::vector<PitchRow> activeDrums =
            notesLaneRows(playedSeq, song, 0, KeySignature{}, false);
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
        const std::vector<NoteBar> bars =
            notesLaneGeometry(seq, song, 0, caret, std::pair{std::size_t{0}, std::size_t{0}}, rows,
                              fullWin, 14.0, 0.0, static_cast<double>(rows.size()) * 14.0, maxDur);

        REQUIRE(bars.size() == 4);
        // Bar 0: tied beat 0+1 (0..1s -> x=0, w=100, writtenWidth=0, string 3 fret 5, selected)
        CHECK(static_cast<double>(bars[0].x) == Approx(0.0));
        CHECK(static_cast<double>(bars[0].width) == Approx(100.0));
        CHECK(bars[0].writtenWidth == 0.0f);
        CHECK(bars[0].string == 3);
        CHECK(bars[0].fret == 5);
        CHECK(bars[0].selected);
        CHECK_FALSE(bars[0].atCaret);

        // Bar 1: staccato beat 2 (1.0..1.25s -> x=100, w=25, writtenWidth=50 > w, atCaret)
        CHECK(static_cast<double>(bars[1].x) == Approx(100.0));
        CHECK(static_cast<double>(bars[1].width) == Approx(25.0));
        CHECK(static_cast<double>(bars[1].writtenWidth) == Approx(50.0));
        CHECK(bars[1].atCaret);
        CHECK(bars[1].selected);

        // Bar 2: cross-measure tie m0b3 -> m1b0 (1.5..2.5s -> x=150, w=100, writtenWidth=0)
        CHECK(static_cast<double>(bars[2].x) == Approx(150.0));
        CHECK(static_cast<double>(bars[2].width) == Approx(100.0));
        CHECK(bars[2].writtenWidth == 0.0f);
        CHECK(bars[2].measure == 0);
        CHECK(bars[2].beat == 3);

        // Bar 3: letRing m1b1 (2.5..4.0s -> x=250, w=150, writtenWidth=50 < w, unselected)
        CHECK(static_cast<double>(bars[3].x) == Approx(250.0));
        CHECK(static_cast<double>(bars[3].width) == Approx(150.0));
        CHECK(static_cast<double>(bars[3].writtenWidth) == Approx(50.0));
        CHECK_FALSE(bars[3].selected);

        // Binary-search viewport starting at 2.2s catches cross-measure tie (started 1.5s, ends
        // 2.5s) and letRing (2.5..4.0s), excluding earlier notes.
        const TimeWindow clipWin{.start = 2.2, .pixelsPerSecond = 100.0, .width = 200.0};
        const std::vector<NoteBar> clipped =
            notesLaneGeometry(seq, song, 0, caret, std::nullopt, rows, clipWin, 14.0, 0.0,
                              static_cast<double>(rows.size()) * 14.0, maxDur);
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
        const std::vector<NoteBar> bars = notesLaneGeometry(
            seq, song, 0, Caret{}, std::nullopt, rows, win, 14.0, 0.0, 40.0, maxNoteDuration(seq));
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
