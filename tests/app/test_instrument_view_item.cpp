// SPDX-License-Identifier: AGPL-3.0-or-later
// Qt Quick item tests for InstrumentView (zero redundant repaints, light/dark
// painting, mouse clicks, capo exclusion) and CaretEditor::toggleInstrumentNote
// (fretted/keyboard add, replace, remove, tie cleanup, percussion no-op, undo/redo)
// (ADR-0378, ADR-0497).
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/edit_session.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>
#include <ghostnote/core/validation.hpp>

#include "caret_editor.hpp"
#include "instrument_art.hpp"
#include "instrument_view.hpp"
#include "instrument_view_item.hpp"
#include "lower_panel.hpp"
#include "score_document.hpp"
#include "settle.hpp"
#include "songs_to_edit.hpp"
#include <QColor>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEvent>
#include <QHoverEvent>
#include <QImage>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPointF>
#include <QQuickWindow>
#include <QSizeF>
#include <QString>
#include <QVariantList>
#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

namespace {

using ghostnote::app::CaretEditor;
using ghostnote::app::InstrumentView;
using ghostnote::app::InstrumentViewKind;
using ghostnote::app::ScoreDocument;
using ghostnote::app::TimeAxis;
using ghostnote::app::testing::settle;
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
    view.setSurface(QColor(Qt::white));
    view.setBar(QColor(0xf3, 0xf2, 0xef));
    view.setLineColour(QColor(0xd0, 0xce, 0xc8));
    view.setInk(QColor(0x18, 0x17, 0x15));
    view.setInkSoft(QColor(0x66, 0x64, 0x60));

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
    view.setOptionsState(QStringLiteral("next=1;others=1;labels=letters;overlay=scale;left=1"));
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
                     [&auditioned](int midi, int, int) { auditioned.push_back(midi); });

    REQUIRE(view.snapshot().capo == 2);
    REQUIRE(view.fretboard().fretSlots.size() >= 10);
    REQUIRE(view.fretboard().stringY.size() == 6);

    // String 2, fret 3 from the capo at 2: B3(59) + 2 + 3 = 64. A press only
    // sounds until the instrument is being written on.
    const QPointF s2f3 =
        view.toItem(QPointF(view.fretboard().fretSlots[3].center(), view.fretboard().stringY[1]));
    REQUIRE(sendMousePress(view, s2f3, Qt::LeftButton));
    CHECK(auditioned == std::vector<int>{64});
    CHECK(doc.undoName() == ScoreDocument::tr("Change tuning"));
    CHECK(*doc.song() == initialSong);
    // Not even that when it is to be silent.
    view.setOptionsState(QStringLiteral("sound=0"));
    REQUIRE(sendMousePress(view, s2f3, Qt::LeftButton));
    CHECK(auditioned.size() == 1);
    view.setOptionsState({});
    auditioned.clear();

    view.setEditing(true);
    REQUIRE(sendMousePress(view, s2f3, Qt::LeftButton));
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
    REQUIRE(sendMousePress(view, s2f3, Qt::LeftButton));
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

TEST_CASE("InstrumentView: a harmonic played lights the fret it is touched at",
          "[app][instrument_view]") {
    using namespace ghostnote;
    // As the same fret of a plain note does, though it sounds an octave higher.
    const auto playedAt7 = [](core::HarmonicKind kind) {
        core::Song song;
        song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("electric-guitar")));
        song.appendMeasures(1);
        core::Staff& staff = song.track(0).staff(0);
        core::Note note = staff.frettedNoteAt(0, 3, 7);
        note.effects.harmonic.kind = kind;
        note.effects.harmonic.fretTenths = 70;
        core::Beat beat;
        beat.duration = core::Duration(core::NoteValue::Whole);
        beat.notes = {note};
        staff.measure(0).voices[0].beats = {beat};
        const audio::Sequence sequence(song);
        const app::InstrumentViewOptions options;
        const app::InstrumentSnapshot shown = app::instrumentSnapshot(
            song, &sequence, {.track = 0}, 0.1, options, app::maxNoteDuration(sequence));
        REQUIRE(shown.active.size() == 1);
        CHECK(shown.active.front().midi == (kind == core::HarmonicKind::None ? 62 : 74));
        const app::FretboardGeometry neck = app::fretboardGeometry(shown, 900.0, 230.0);
        QImage frame(900, 230, QImage::Format_ARGB32_Premultiplied);
        frame.fill(Qt::black);
        QPainter painter(&frame);
        app::InstrumentArt().paint(painter, {.shown = shown,
                                             .options = options,
                                             .neck = neck,
                                             .keys = {},
                                             .palette = {},
                                             .view = QSizeF(900.0, 230.0)});
        return frame;
    };
    CHECK(playedAt7(core::HarmonicKind::Natural) == playedAt7(core::HarmonicKind::None));
}

TEST_CASE("InstrumentView: every instrument is painted at every size, and its notes are lit",
          "[app][instrument_view]") {
    SongToEdit loaded("new");
    ScoreDocument& doc = loaded.score;
    QQuickWindow window;
    InstrumentView view(window.contentItem());
    view.setSize(QSizeF(900.0, 230.0));
    view.setDocument(&doc);
    view.setEditor(&loaded.editor);
    const auto painted = [&view] {
        QImage frame(view.size().toSize(), QImage::Format_ARGB32_Premultiplied);
        frame.fill(Qt::magenta);
        QPainter painter(&frame);
        view.paint(&painter);
        return frame;
    };
    const auto show = [&](bool dark) {
        view.setSurface(dark ? QColor(0x1c, 0x1b, 0x20) : QColor(Qt::white));
        view.setBar(dark ? QColor(0x14, 0x13, 0x18) : QColor(0xf3, 0xf2, 0xef));
        view.setInk(dark ? QColor(Qt::white) : QColor(Qt::black));
    };
    int track = 0;
    for (const auto& [preset, program, kind] :
         {std::tuple{"electric-guitar", 25, "fretboard"},
          std::tuple{"electric-bass", 33, "fretboard"}, std::tuple{"ukulele", 24, "fretboard"},
          std::tuple{"violin", 40, "fretboard"}, std::tuple{"piano", 0, "keyboard"},
          std::tuple{"piano", 12, "bars"}, std::tuple{"piano", 13, "bars"},
          std::tuple{"piano", 11, "bars"}, std::tuple{"flute", 73, "wind"},
          std::tuple{"alto-sax", 65, "wind"}, std::tuple{"flute", 71, "wind"},
          std::tuple{"trumpet", 56, "wind"}, std::tuple{"flute", 53, "voice"}}) {
        CAPTURE(preset, program);
        doc.addTrack(QString::fromLatin1(preset));
        REQUIRE(loaded.laidOut());
        ++track;
        REQUIRE(doc.tracks().size() == track + 1);
        doc.setCaretTrack(track);
        doc.setTrackProgram(track, program);
        REQUIRE(settle([&] { return view.kind() == QLatin1StringView(kind); }));
        const QImage silent = painted();
        CHECK_FALSE(view.about().isEmpty());
        const bool neck = view.kind() == QStringLiteral("fretboard");
        loaded.editor.toggleInstrumentNote(neck ? 1 : 0, neck ? 5 : -1, 72);
        REQUIRE(loaded.laidOut());
        REQUIRE(settle([&] { return view.snapshot().active.size() == 1; }));
        CHECK(painted() != silent);
        for (const bool dark : {true, false}) {
            show(dark);
            for (const QSizeF size : {QSizeF(1500.0, 420.0), QSizeF(700.0, 200.0),
                                      QSizeF(320.0, 90.0), QSizeF(5.0, 3.0)}) {
                view.setSize(size);
                const QImage frame = painted();
                // No pixel of the view is left unpainted.
                CHECK(frame.pixelColor(0, 0) != QColor(Qt::magenta));
                CHECK(frame.pixelColor(frame.width() - 1, frame.height() - 1) !=
                      QColor(Qt::magenta));
            }
        }
        view.setSize(QSizeF(900.0, 230.0));
    }
}

TEST_CASE("CaretEditor: a key pressed on a neck shown as a keyboard is written on its strings",
          "[app][instrument_view]") {
    SongToEdit loaded("new");
    ScoreDocument& doc = loaded.score;
    using Notes = std::vector<std::tuple<int, int, int>>; // string, fret and MIDI number
    const auto written = [&doc] {
        Notes notes;
        for (const auto& note : doc.song()->track(0).staff(0).measure(0).voices[0].beats[0].notes) {
            REQUIRE(note.position);
            notes.emplace_back(note.position->string, note.position->fret, note.pitch.midiNumber());
        }
        return notes;
    };
    const auto press = [&](int midi) {
        loaded.editor.toggleInstrumentNote(0, -1, midi);
        REQUIRE(loaded.laidOut());
    };
    press(64);
    CHECK(written() == Notes{{1, 0, 64}});
    press(65); // the first string has a note already
    CHECK(written() == Notes{{1, 0, 64}, {2, 6, 65}});
    press(64); // again takes it away
    CHECK(written() == Notes{{2, 6, 65}});
    press(20); // no string goes so low
    CHECK(written() == Notes{{2, 6, 65}});
}

TEST_CASE("CaretEditor: a key pressed goes where the hand is, as a note written there",
          "[app][instrument_view]") {
    // ADR-0503: after a note at the ninth fret, D4 is not down at the third of the second string.
    namespace core = ghostnote::core;
    SongToEdit loaded("new");
    ScoreDocument& doc = loaded.score;
    core::Song working = *doc.song();
    working.track(0).staff(0).measure(0).voices[0].beats = {
        core::Beat{.duration = core::Duration(core::NoteValue::Quarter),
                   .notes = {core::Note{.pitch = core::Pitch::fromMidi(64),
                                        .position = core::FretPosition{.string = 3, .fret = 9}}}}};
    REQUIRE(doc.executeEdit(core::replaceMeasures(*doc.song(), working, "Notes")));
    REQUIRE(loaded.laidOut());
    doc.caretToNote(0, 0, 0, 0, 1, 2);
    loaded.editor.toggleInstrumentNote(0, -1, 62);
    REQUIRE(loaded.laidOut());
    const auto& beats = doc.song()->track(0).staff(0).measure(0).voices[0].beats;
    REQUIRE(beats.size() >= 2);
    REQUIRE(beats[1].notes.size() == 1);
    CHECK(int{beats[1].notes[0].position->string} == 3);
    CHECK(int{beats[1].notes[0].position->fret} == 7);
}

TEST_CASE("InstrumentView: other strings forget the place under the pointer, and keep their name "
          "with a capo",
          "[app][instrument_view]") {
    SongToEdit loaded("new");
    ScoreDocument& doc = loaded.score;
    const QString six = doc.trackTuning(0).value(QStringLiteral("notes")).toString();
    doc.addTrack(QStringLiteral("electric-guitar"));
    REQUIRE(loaded.laidOut());
    doc.setTrackTuning(1, QStringLiteral("B1 ") + six, 0, true);
    REQUIRE(loaded.laidOut());

    QQuickWindow window;
    InstrumentView view(window.contentItem());
    view.setSize(QSizeF(1000.0, 260.0));
    view.setDocument(&doc);
    doc.setCaretTrack(1);
    REQUIRE(view.fretboard().stringY.size() == 7);
    const QPointF low =
        view.toItem(QPointF(view.fretboard().fretSlots[3].center(), view.fretboard().stringY[6]));
    QHoverEvent over(QEvent::HoverMove, low, low, low);
    QCoreApplication::sendEvent(&view, &over);
    REQUIRE_FALSE(view.pointed().isEmpty());
    doc.setCaretTrack(0);
    REQUIRE(view.fretboard().stringY.size() == 6);
    CHECK(view.pointed().isEmpty());

    const QString standard = view.about();
    doc.setTrackTuning(0, six, 2, true);
    REQUIRE(loaded.laidOut());
    REQUIRE(view.snapshot().capo == 2);
    CHECK(view.about() == standard);
}

TEST_CASE("InstrumentView: the sounds to choose from have the track's own",
          "[app][instrument_view]") {
    SongToEdit loaded("new");
    ScoreDocument& doc = loaded.score;
    InstrumentView view;
    view.setDocument(&doc);
    const auto programs = [&] {
        std::vector<int> each;
        for (const QVariant& sound : view.sounds()) {
            CHECK_FALSE(sound.toMap().value(QStringLiteral("name")).toString().isEmpty());
            each.push_back(sound.toMap().value(QStringLiteral("program")).toInt());
        }
        return each;
    };
    doc.setTrackProgram(0, 27);
    REQUIRE(loaded.laidOut());
    CHECK(programs() == std::vector{27, 25, 24});
    doc.setTrackProgram(0, 30); // distortion
    REQUIRE(loaded.laidOut());
    CHECK(programs() == std::vector{27, 25, 24, 30});
}

TEST_CASE("InstrumentView: the open strings are spelled again in another key",
          "[app][instrument_view]") {
    // Where there are no fonts each letter is a box: Spanish tells them apart,
    // for Sol sharp is longer than La flat.
    const QLocale before;
    QLocale::setDefault(QLocale(QLocale::Spanish));
    SongToEdit loaded("new");
    ScoreDocument& doc = loaded.score;
    doc.setTrackTuning(0, QStringLiteral("Eb2 Ab2 Db3 Gb3 Bb3 Eb4"), 0, true);
    REQUIRE(loaded.laidOut());
    QQuickWindow window;
    InstrumentView view(window.contentItem());
    view.setSize(QSizeF(1000.0, 260.0));
    view.setDocument(&doc);
    view.setOptionsState(QStringLiteral("labels=none"));
    const auto painted = [&view] {
        QImage frame(view.size().toSize(), QImage::Format_RGB32);
        QPainter painter(&frame);
        view.paint(&painter);
        return frame;
    };
    doc.setKeySignature(-3, false);
    REQUIRE(loaded.laidOut());
    const QImage flats = painted();
    CHECK(flats == painted());
    doc.setKeySignature(4, false);
    REQUIRE(loaded.laidOut());
    CHECK(flats != painted());
    QLocale::setDefault(before);
}

TEST_CASE("InstrumentView: what painting an instrument and a new note costs",
          "[!benchmark][app][instrument_view]") {
    SongToEdit loaded("new");
    ScoreDocument& doc = loaded.score;
    QQuickWindow window;
    InstrumentView view(window.contentItem());
    view.setSize(QSizeF(1400.0, 300.0));
    view.setDocument(&doc);
    view.setEditor(&loaded.editor);
    QImage frame(view.size().toSize(), QImage::Format_ARGB32_Premultiplied);
    const auto paint = [&] {
        QPainter painter(&frame);
        view.paint(&painter);
        return frame.pixel(5, 5);
    };
    const auto measure = [&](const std::string& name) {
        bool wider = false;
        BENCHMARK("the whole " + name) {
            wider = !wider; // another size is another picture
            view.setSize(QSizeF(wider ? 1399.0 : 1400.0, 300.0));
            return paint();
        };
        BENCHMARK("a new note on the " + name) {
            return paint();
        };
    };
    doc.typeDigit(3);
    REQUIRE(loaded.laidOut());
    measure("neck");
    int track = 0;
    for (const auto& [preset, program, name] :
         {std::tuple{"piano", 0, "keyboard"}, std::tuple{"piano", 12, "marimba"},
          std::tuple{"flute", 73, "flute"}, std::tuple{"trumpet", 56, "trumpet"},
          std::tuple{"flute", 53, "voice"}}) {
        doc.addTrack(QString::fromLatin1(preset));
        REQUIRE(loaded.laidOut());
        doc.setCaretTrack(++track);
        doc.setTrackProgram(track, program);
        loaded.editor.toggleInstrumentNote(0, -1, 62);
        REQUIRE(loaded.laidOut());
        measure(name);
    }
}
