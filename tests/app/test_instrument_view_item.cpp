// SPDX-License-Identifier: AGPL-3.0-or-later
// Qt Quick item tests for InstrumentView (zero redundant repaints, light/dark
// painting, mouse clicks, capo exclusion) and CaretEditor::toggleInstrumentNote
// (fretted/keyboard add, replace, remove, tie cleanup, percussion no-op, undo/redo)
// (ADR-0378).
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/edit_session.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>
#include <ghostnote/core/validation.hpp>

#include "caret_editor.hpp"
#include "instrument_view.hpp"
#include "instrument_view_item.hpp"
#include "lower_panel.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include <QColor>
#include <QCoreApplication>
#include <QElapsedTimer>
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

#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <vector>

namespace {

using ghostnote::app::CaretEditor;
using ghostnote::app::InstrumentView;
using ghostnote::app::InstrumentViewKind;
using ghostnote::app::ScoreDocument;
using ghostnote::app::TimeAxis;
using ghostnote::app::testing::SongToEdit;

bool sendMousePress(QQuickItem& item, const QPointF& pos, Qt::MouseButton button) {
    QMouseEvent event(QEvent::MouseButtonPress, pos, pos, button, button, Qt::NoModifier);
    return QCoreApplication::sendEvent(&item, &event);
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

template <typename Done>
bool settle(Done done) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < 15000) {
        QCoreApplication::processEvents();
    }
    return done();
}

void pump(int ms) {
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < ms) {
        QCoreApplication::processEvents();
    }
}

} // namespace

TEST_CASE("InstrumentView: snapshot equality skips repaints on unchanged playback and string "
          "moves",
          "[app][instrument_view]") {
    SongToEdit loaded("new");
    ScoreDocument& doc = loaded.score;
    CaretEditor& editor = loaded.editor;

    // Enter two quarter notes: beat 0 on string 6 fret 3 (G2), beat 1 on string 5 fret 2 (B2).
    doc.typeDigit(3);
    REQUIRE(loaded.laidOut());
    doc.moveCaret(ScoreDocument::CaretMove::NextBeat);
    doc.typeDigit(2);
    REQUIRE(loaded.laidOut());
    doc.moveCaret(ScoreDocument::CaretMove::PreviousBeat);
    doc.moveCaret(ScoreDocument::CaretMove::StringUp);
    // Start at beat 0 on string 1 (to verify string-only moves do not repaint).
    REQUIRE(doc.caret().beat == 0);

    // Add a piano track and a drum track for kind switching checks.
    doc.addTrack(QStringLiteral("piano"));
    REQUIRE(loaded.laidOut());
    doc.addTrack(QStringLiteral("drum-kit"));
    REQUIRE(loaded.laidOut());
    doc.setCaretTrack(0);
    REQUIRE(loaded.laidOut());

    QQuickWindow window;
    window.resize(720, 220);

    TimeAxis axis;
    axis.setSequence(doc.sequence(), doc.sequenceSong());
    QObject::connect(&doc, &ScoreDocument::sequenceChanged, &axis,
                     [&] { axis.setSequence(doc.sequence(), doc.sequenceSong()); });

    InstrumentView view(window.contentItem());
    view.setSize(QSizeF(720.0, 200.0));
    view.setAxis(&axis);
    view.setDocument(&doc);
    view.setEditor(&editor);
    view.setTrackHues(QVariantList{QColor(0x1f, 0x77, 0xb4), QColor(0xd9, 0x5f, 0x02)});
    view.setSurface(QColor(Qt::white));
    view.setBar(QColor(0xf3, 0xf2, 0xef));
    view.setLineColour(QColor(0xd0, 0xce, 0xc8));
    view.setInk(QColor(0x18, 0x17, 0x15));
    view.setInkSoft(QColor(0x66, 0x64, 0x60));
    view.setAccent(QColor(0x6c, 0x4c, 0xf5));
    view.setAccentInk(QColor(0x52, 0x38, 0xc8));
    view.setAccentWash(QColor(0x6c, 0x4c, 0xf5, 36));

    CHECK(view.kind() == QStringLiteral("fretboard"));
    CHECK(view.snapshot().kind == InstrumentViewKind::Fretboard);

    int kindChanges = 0;
    QObject::connect(&view, &InstrumentView::kindChanged, [&kindChanges] { ++kindChanges; });

    // Direct paint check (light theme).
    const int paintsBefore = InstrumentView::paints();
    QImage frame(720, 200, QImage::Format_ARGB32_Premultiplied);
    frame.fill(QColor(0xf3, 0xf2, 0xef));
    {
        QPainter painter(&frame);
        view.paint(&painter);
    }
    CHECK(InstrumentView::paints() == paintsBefore + 1);
    CHECK(hasInk(frame, QColor(0xf3, 0xf2, 0xef).rgb()));

    // Show window and settle initial scene paint.
    window.show();
    REQUIRE(settle([&] { return InstrumentView::paints() > paintsBefore + 1; }));
    const int settledStopped = InstrumentView::paints();

    // Moving caret between strings on the same beat does NOT trigger a repaint.
    doc.moveCaret(ScoreDocument::CaretMove::StringDown);
    pump(60);
    CHECK(InstrumentView::paints() == settledStopped);

    // Move caret to empty rest at beat 2 so stopped active notes are empty.
    doc.moveCaret(ScoreDocument::CaretMove::NextBeat);
    doc.moveCaret(ScoreDocument::CaretMove::NextBeat);
    REQUIRE(doc.caret().beat == 2);
    REQUIRE(settle([&] { return view.snapshot().active.empty(); }));
    const int settledEmpty = InstrumentView::paints();

    // Entering playback at t=0.05 (inside beat 0's quarter note [0.0, 0.5)) repaints once.
    view.setPlaying(true);
    axis.setPosition(0.05);
    REQUIRE(settle([&] { return InstrumentView::paints() > settledEmpty; }));
    const int settledPlay = InstrumentView::paints();

    // Advancing the cursor within the same sounding note does NOT repaint.
    for (const double t : {0.10, 0.18, 0.25, 0.35, 0.42}) {
        axis.setPosition(t);
        QCoreApplication::processEvents();
    }
    pump(60);
    CHECK(InstrumentView::paints() == settledPlay);

    // Crossing the beat boundary into beat 1's note (t=0.55) DOES repaint!
    axis.setPosition(0.55);
    REQUIRE(settle([&] { return InstrumentView::paints() > settledPlay; }));

    // Toggling Show options (including left-handed orientation, labels, scale overlay) updates.
    const int beforeOpts = InstrumentView::paints();
    view.setOptionsState(QStringLiteral("next=1;others=1;labels=notes;overlay=scale;left=1"));
    REQUIRE(settle([&] { return InstrumentView::paints() > beforeOpts; }));

    // Dark-theme paint check on keyboard track and percussion track.
    view.setPlaying(false);
    axis.setPosition(-1.0);
    view.setSurface(QColor(0x1c, 0x1b, 0x20));
    view.setBar(QColor(0x14, 0x13, 0x18));
    view.setInk(QColor(0xf2, 0xf0, 0xeb));
    doc.setCaretTrack(1);
    REQUIRE(settle([&] { return view.kind() == QStringLiteral("keyboard"); }));
    CHECK(kindChanges == 1);

    QImage keyImg(720, 200, QImage::Format_ARGB32_Premultiplied);
    keyImg.fill(QColor(0x14, 0x13, 0x18));
    {
        QPainter painter(&keyImg);
        view.paint(&painter);
    }
    CHECK(hasInk(keyImg, QColor(0x14, 0x13, 0x18).rgb()));

    doc.setCaretTrack(2);
    REQUIRE(settle([&] { return view.kind() == QStringLiteral("none"); }));
    CHECK(kindChanges == 2);
}

TEST_CASE("InstrumentView & CaretEditor::toggleInstrumentNote: clicks edit in 1 undo step, "
          "audition, and respect capo/ties/percussion",
          "[app][instrument_view]") {
    SongToEdit loaded("new");
    ScoreDocument& doc = loaded.score;
    CaretEditor& editor = loaded.editor;

    // Set capo = 2 on guitar track to test capo hit exclusion and open-at-capo clicks.
    const QString tuningNotes = doc.trackTuning(0).value(QStringLiteral("notes")).toString();
    doc.setTrackTuning(0, tuningNotes, 2, true);
    REQUIRE(loaded.laidOut());
    REQUIRE(doc.trackTuning(0).value(QStringLiteral("capo")).toInt() == 2);
    const ghostnote::core::Song initialSong = *doc.song();

    QQuickWindow window;
    window.resize(720, 200);
    TimeAxis axis;
    axis.setSequence(doc.sequence(), doc.sequenceSong());
    QObject::connect(&doc, &ScoreDocument::sequenceChanged, &axis,
                     [&] { axis.setSequence(doc.sequence(), doc.sequenceSong()); });

    InstrumentView view(window.contentItem());
    view.setSize(QSizeF(720.0, 200.0));
    view.setAxis(&axis);
    view.setDocument(&doc);
    view.setEditor(&editor);

    std::vector<int> auditioned;
    QObject::connect(&view, &InstrumentView::noteAuditionRequested,
                     [&auditioned](int midi) { auditioned.push_back(midi); });

    REQUIRE(view.snapshot().capo == 2);
    REQUIRE(view.fretboard().capo == 2);
    REQUIRE(view.fretboard().fretSlots.size() >= 10);
    REQUIRE(view.fretboard().stringY.size() == 6);

    // Click behind capo (physical fret 1 < capo 2) -> ignored, no edit, no audition.
    const QPointF behindCapo(view.fretboard().fretSlots[1].center(), view.fretboard().stringY[1]);
    sendMousePress(view, behindCapo, Qt::LeftButton);
    CHECK(auditioned.empty());
    CHECK(doc.undoName() == ScoreDocument::tr("Change tuning"));
    CHECK(*doc.song() == initialSong);

    // Click string 2, physical fret 5 (relative fret 3 under capo 2 -> B3(59) + 2 + 3 = 64).
    const QPointF s2f5(view.fretboard().fretSlots[5].center(), view.fretboard().stringY[1]);
    REQUIRE(sendMousePress(view, s2f5, Qt::LeftButton));
    REQUIRE(loaded.laidOut());
    REQUIRE(auditioned == std::vector<int>{64});
    CHECK(doc.canUndo());
    CHECK(doc.undoName() == ScoreDocument::tr("Add note"));
    {
        const auto& notes = doc.song()->track(0).staff(0).measure(0).voices[0].beats[0].notes;
        REQUIRE(notes.size() == 1);
        CHECK(notes[0].position->string == 2);
        CHECK(notes[0].position->fret == 3);
        CHECK(notes[0].pitch.midiNumber() == 64);
    }

    // Click same spot again -> toggles note off in 1 undo step, leaves rest beat.
    REQUIRE(sendMousePress(view, s2f5, Qt::LeftButton));
    REQUIRE(loaded.laidOut());
    CHECK(auditioned == std::vector<int>{64, 64});
    CHECK(doc.undoName() == ScoreDocument::tr("Delete note"));
    CHECK(doc.song()->track(0).staff(0).measure(0).voices[0].beats[0].notes.empty());

    // Undo restores the note; second undo restores initial song.
    doc.undo();
    REQUIRE(loaded.laidOut());
    CHECK(doc.song()->track(0).staff(0).measure(0).voices[0].beats[0].notes.size() == 1);
    doc.undo();
    REQUIRE(loaded.laidOut());
    CHECK(*doc.song() == initialSong);

    // Direct CaretEditor::toggleInstrumentNote checks:
    // 1. Add on string 3 fret 2, then string 1 fret 0 (chord sorted string 1 then 3).
    editor.toggleInstrumentNote(3, 2, 57);
    REQUIRE(loaded.laidOut());
    editor.toggleInstrumentNote(1, 0, 66);
    REQUIRE(loaded.laidOut());
    {
        const auto& notes = doc.song()->track(0).staff(0).measure(0).voices[0].beats[0].notes;
        REQUIRE(notes.size() == 2);
        CHECK(notes[0].position->string == 1);
        CHECK(notes[0].position->fret == 0);
        CHECK(notes[1].position->string == 3);
        CHECK(notes[1].position->fret == 2);
    }

    // 2. Replace fret on same string 3 (fret 2 -> fret 4) leaves 1 note on string 3.
    editor.toggleInstrumentNote(3, 4, 59);
    REQUIRE(loaded.laidOut());
    {
        const auto& notes = doc.song()->track(0).staff(0).measure(0).voices[0].beats[0].notes;
        REQUIRE(notes.size() == 2);
        CHECK(notes[1].position->string == 3);
        CHECK(notes[1].position->fret == 4);
    }
    doc.undo(); // single undo reverts fret 4 -> fret 2
    REQUIRE(loaded.laidOut());
    CHECK(doc.song()->track(0).staff(0).measure(0).voices[0].beats[0].notes[1].position->fret == 2);

    // 3. Forward tie safety: fill the 4/4 bar, tie beat 1 to beat 0 on string 3 fret 2, then toggle
    // beat 0 off.
    doc.moveCaret(ScoreDocument::CaretMove::NextBeat);
    editor.toggleInstrumentNote(3, 2, 57);
    REQUIRE(loaded.laidOut());
    editor.toggleEffect(static_cast<int>(ghostnote::core::NoteEffect::Tie));
    REQUIRE(loaded.laidOut());
    doc.moveCaret(ScoreDocument::CaretMove::NextBeat);
    editor.toggleInstrumentNote(3, 2, 57);
    REQUIRE(loaded.laidOut());
    doc.moveCaret(ScoreDocument::CaretMove::NextBeat);
    editor.toggleInstrumentNote(3, 2, 57);
    REQUIRE(loaded.laidOut());
    REQUIRE(doc.song()
                ->track(0)
                .staff(0)
                .measure(0)
                .voices[0]
                .beats[1]
                .notes[0]
                .effects.tiedFromPrevious);
    doc.moveCaret(ScoreDocument::CaretMove::PreviousBeat);
    doc.moveCaret(ScoreDocument::CaretMove::PreviousBeat);
    doc.moveCaret(ScoreDocument::CaretMove::PreviousBeat);
    REQUIRE(doc.caret().beat == 0);
    editor.toggleInstrumentNote(3, 2, 57);
    REQUIRE(loaded.laidOut());
    CHECK_FALSE(doc.song()
                    ->track(0)
                    .staff(0)
                    .measure(0)
                    .voices[0]
                    .beats[1]
                    .notes[0]
                    .effects.tiedFromPrevious);
    CHECK(ghostnote::core::validate(*doc.song()).empty());

    // 4. Unfretted keyboard track: add C4 (60), add E4 (64), toggle off C4, undo/redo.
    doc.addTrack(QStringLiteral("piano"));
    REQUIRE(loaded.laidOut());
    doc.setCaretTrack(1);
    REQUIRE(loaded.laidOut());
    editor.toggleInstrumentNote(0, -1, 60);
    REQUIRE(loaded.laidOut());
    editor.toggleInstrumentNote(0, -1, 64);
    REQUIRE(loaded.laidOut());
    {
        const auto& notes = doc.song()->track(1).staff(0).measure(0).voices[0].beats[0].notes;
        REQUIRE(notes.size() == 2);
        CHECK(notes[0].pitch.midiNumber() == 64);
        CHECK(notes[1].pitch.midiNumber() == 60);
    }
    editor.toggleInstrumentNote(0, -1, 60);
    REQUIRE(loaded.laidOut());
    {
        const auto& notes = doc.song()->track(1).staff(0).measure(0).voices[0].beats[0].notes;
        REQUIRE(notes.size() == 1);
        CHECK(notes[0].pitch.midiNumber() == 64);
    }
    doc.undo();
    REQUIRE(loaded.laidOut());
    CHECK(doc.song()->track(1).staff(0).measure(0).voices[0].beats[0].notes.size() == 2);
    doc.redo();
    REQUIRE(loaded.laidOut());
    CHECK(doc.song()->track(1).staff(0).measure(0).voices[0].beats[0].notes.size() == 1);

    // 5. Percussion track: safe no-op.
    doc.addTrack(QStringLiteral("drum-kit"));
    REQUIRE(loaded.laidOut());
    doc.setCaretTrack(2);
    REQUIRE(loaded.laidOut());
    const ghostnote::core::Song beforeDrum = *doc.song();
    editor.toggleInstrumentNote(1, 0, 38);
    CHECK(*doc.song() == beforeDrum);
}

TEST_CASE("InstrumentView: playing, the notes under the cursor whatever speed each sequence plays",
          "[app][instrument_view]") {
    // Another speed was asked for: the axis marks the sequence made at it
    // while playback still plays, and counts its position in, the one before
    // (ADR-0286). The view shows the notes where the cursor stands, not those
    // at the same seconds of the other sequence.
    SongToEdit loaded("new");
    ScoreDocument& doc = loaded.score;
    const auto typedAt = ghostnote::core::EditSession::Clock::now();
    doc.typeDigit(3, typedAt); // beat 0, a quarter: half a second at full speed
    REQUIRE(loaded.laidOut());
    doc.moveCaret(ScoreDocument::CaretMove::NextBeat);
    doc.typeDigit(5, typedAt + std::chrono::seconds(10)); // beat 1
    REQUIRE(loaded.laidOut());

    const std::shared_ptr<const ghostnote::audio::Sequence> full = doc.sequence();
    doc.setSpeed(50);
    REQUIRE(settle([&] { return doc.sequence() != full && !doc.busy(); }));
    REQUIRE(doc.sequence()->speed() == 0.5);

    QQuickWindow window;
    TimeAxis axis; // marks the half-speed sequence
    axis.setSequence(doc.sequence(), doc.sequenceSong());
    InstrumentView view(window.contentItem());
    view.setSize(QSizeF(720.0, 200.0));
    view.setAxis(&axis);
    view.setDocument(&doc);
    view.setPlaying(true);

    const auto fretsPlayed = [&view] {
        std::vector<int> frets;
        for (const auto& note : view.snapshot().active) {
            frets.push_back(note.fret);
        }
        return frets;
    };
    // 0.55 s into the full-speed sequence that still plays: beat 1. The same
    // seconds of the half-speed sequence are still beat 0.
    axis.setPositionSpeed(1.0);
    axis.setPosition(0.55);
    CHECK(fretsPlayed() == std::vector<int>{5});
    // Counted in the half-speed sequence once it plays: the same place.
    axis.setPositionSpeed(0.5);
    axis.setPosition(1.1);
    CHECK(fretsPlayed() == std::vector<int>{5});

    // An edit that changes the sound: until the axis has its sequence, the
    // notes played are read in the song the axis's sequence was built from.
    doc.typeDigit(7, typedAt + std::chrono::seconds(20));
    REQUIRE(loaded.laidOut());
    REQUIRE(doc.sequenceSong() != axis.song());
    axis.setPosition(1.2);
    CHECK(fretsPlayed() == std::vector<int>{5});
    axis.setSequence(doc.sequence(), doc.sequenceSong());
    CHECK(fretsPlayed() == std::vector<int>{7});
}
