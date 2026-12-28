// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/notation/score_notes.hpp>

#include "caret_editor.hpp"
#include "score_note_tools.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace {
void waitForPage(ghostnote::app::ScoreDocument& document) {
    QElapsedTimer timer;
    timer.start();
    while (document.busy() && timer.elapsed() < 10000) {
        QCoreApplication::processEvents();
    }
    REQUIRE_FALSE(document.busy());
    REQUIRE(document.page(0));
}
} // namespace

TEST_CASE("app.score notes share a selection across notation, tablature and piano roll") {
    using namespace ghostnote;
    app::ScoreDocument document;
    app::ScoreNotePicker tools;
    document.newSong(QStringLiteral("electric-guitar"));
    document.setView(app::ScoreDocument::View::Both);
    document.addRollNoteAt(0, 0, 0, 0, 0, 1, 64);
    document.addRollNoteAt(0, 0, 0, 0, 1, 4, 67);
    waitForPage(document);
    document.clearRollSelection();
    const auto notes = notation::scoreNotes(*document.page(0), *document.editedSong());
    REQUIRE(notes.size() == 4);
    const QPointF first(notes.front().centre.x, notes.front().centre.y);
    const QPointF last(notes.back().centre.x, notes.back().centre.y);
    const auto page = document.page(0);
    const auto head =
        std::ranges::find(page->glyphs, notation::Role::Notehead, &notation::GlyphItem::role);
    REQUIRE(head != page->glyphs.end());
    REQUIRE(tools.hit(&document, 0, QPointF(head->origin.x + 0.6, head->origin.y)));
    REQUIRE_FALSE(tools.tap(&document, 0, {}, 0));
    REQUIRE(tools.tap(&document, 0, first, 0));
    REQUIRE(document.rollSelectionCount() == 1);
    const auto sample = document.selectedNotePreview();
    CHECK(sample.value(QStringLiteral("pitch")).toString() == QStringLiteral("E4"));
    CHECK(sample.value(QStringLiteral("pitchUp")).toString() == QStringLiteral("F4"));
    CHECK(sample.value(QStringLiteral("lengthUp")) != sample.value(QStringLiteral("length")));
    CHECK(sample.value(QStringLiteral("velocityUp")).toInt() >
          sample.value(QStringLiteral("velocity")).toInt());
    CHECK(document.selectedNotePreview() == sample);
    // The caret is on it and marks it: a box says nothing more.
    CHECK(tools.boxes(&document, 0).isEmpty());
    REQUIRE(tools.tap(&document, 0, last, Qt::ShiftModifier));
    REQUIRE(document.rollSelectionCount() == 2);
    CHECK(document.selectedNotePreview().isEmpty());
    REQUIRE(tools.tap(&document, 0, first, Qt::ControlModifier));
    REQUIRE(document.rollSelectionCount() == 1);
    // A box round both, drawn from either corner.
    tools.selectBox(&document, 0, last + QPointF(1.0, 1.0), 0, first - QPointF(1.0, 1.0), false);
    REQUIRE(document.rollSelectionCount() == 2);
    tools.selectBox(&document, 0, first - QPointF(1.0, 1.0), 0, first + QPointF(1.0, 1.0), false);
    REQUIRE(document.rollSelectionCount() == 1);
    tools.selectBox(&document, 0, first - QPointF(1.0, 1.0), 0, last + QPointF(1.0, 1.0), false);
    REQUIRE(document.rollSelectionCount() == 2);
    CHECK(document.selectedNotePreview().isEmpty());
    REQUIRE(tools.boxes(&document, 0).size() == 4);
    REQUIRE(tools.tap(&document, 0, first, 0));
    // To the next space of the staff, half a staff space up.
    const auto target = first - QPointF(0, notes.front().space / 2);
    const auto plan = tools.drag(&document, 0, first, target, true, false);
    CHECK(plan.value(QStringLiteral("key")).toInt() == 65);
    CHECK_FALSE(plan.value(QStringLiteral("label")).toString().isEmpty());
    CHECK(document.editedSong()
              ->track(0)
              .staff(0)
              .measure(0)
              .voices[0]
              .beats.front()
              .notes.front()
              .pitch.midiNumber() == 64);
    // Named as the edit writes it, in the key of the measure.
    const auto down = [&] {
        // Where it is now: a key signature moves it.
        const auto note = notation::scoreNotes(*document.page(0), *document.editedSong()).front();
        const QPointF from(note.centre.x, note.centre.y);
        return tools.drag(&document, 0, from, from + QPointF(0, note.space / 2), true, false)
            .value(QStringLiteral("label"))
            .toString();
    };
    CHECK(down().startsWith(QStringLiteral("D5")));
    document.setKeySignature(-4, false);
    waitForPage(document);
    CHECK(down().startsWith(QStringLiteral("D♭5")));
    document.undo();
    waitForPage(document);
    tools.drag(&document, 0, first, target, true, true);
    waitForPage(document);
    const auto firstKey = [&] {
        return document.editedSong()
            ->track(0)
            .staff(0)
            .measure(0)
            .voices[0]
            .beats.front()
            .notes.front()
            .pitch.midiNumber();
    };
    REQUIRE(firstKey() == 65);
    document.undo();
    waitForPage(document);
    REQUIRE(firstKey() == 64);
}

TEST_CASE("app.score a chord is chosen by its stem and moved across the strings") {
    using namespace ghostnote;
    app::ScoreDocument document;
    app::ScoreNotePicker tools;
    document.newSong(QStringLiteral("electric-guitar"));
    document.setView(app::ScoreDocument::View::Both);
    for (const int key : {52, 57, 60}) {
        document.addRollNoteAt(0, 0, 0, 0, 0, 4, key);
    }
    waitForPage(document);
    document.clearRollSelection();
    const auto page = document.page(0);
    const auto stem =
        std::ranges::find(page->lines, notation::Role::Stem, &notation::LineItem::role);
    REQUIRE(stem != page->lines.end());
    // The end of the stem away from the heads.
    const QPointF tip(stem->to.x, stem->to.y);
    REQUIRE_FALSE(tools.hit(&document, 0, tip));
    const auto under = tools.under(&document, 0, tip, 0.0);
    CHECK(under.value(QStringLiteral("boxes")).toList().size() == 6); // in both views
    CHECK(under.value(QStringLiteral("crowd")).toList().isEmpty());
    REQUIRE(tools.tap(&document, 0, tip, 0));
    CHECK(document.rollSelectionCount() == 3);

    // Seen small, its notes are offered one by one.
    const auto notes = notation::scoreNotes(*page, *document.editedSong());
    const auto number = std::ranges::find_if(notes, &notation::ScoreNote::tablature);
    REQUIRE(number != notes.end());
    const QPointF at(number->centre.x, number->centre.y);
    CHECK(tools.under(&document, 0, at, 100.0).value(QStringLiteral("crowd")).toList().size() == 3);
    tools.chooseOf(&document, 0, at, 1, 2);
    CHECK(document.rollSelectionCount() == 2);
    CHECK_FALSE(tools.chordColumn(&document, 0, at).isEmpty());

    // Only a note already chosen is dragged, unless any is.
    tools.chooseOf(&document, 0, at, 0, 0);
    CHECK(tools.drags(&document, 0, at, false));
    document.clearRollSelection();
    CHECK_FALSE(tools.drags(&document, 0, at, false));
    CHECK(tools.drags(&document, 0, at, true));

    // Down the tablature it keeps its sound on another string, or is refused.
    const auto placeOf = [&] {
        return *document.editedSong()
                    ->track(0)
                    .staff(0)
                    .measure(0)
                    .voices[0]
                    .beats[0]
                    .notes[0]
                    .position;
    };
    const core::FretPosition was = placeOf();
    const auto up = tools.drag(&document, 0, at, at - QPointF(0, number->space), true, true);
    if (was.string == 1) {
        CHECK(up.value(QStringLiteral("invalid")).toBool());
    } else {
        CHECK((up.value(QStringLiteral("invalid")).toBool() || placeOf().string == was.string - 1));
    }
    const auto gone = tools.drag(&document, 0, at, at - QPointF(0, 9 * number->space), true, false);
    CHECK(gone.value(QStringLiteral("invalid")).toBool());
}

TEST_CASE("app.score a harmonic dragged to another string says the fret it goes to") {
    using namespace ghostnote;
    app::ScoreDocument document;
    app::ScoreNotePicker tools;
    document.newSong(QStringLiteral("electric-guitar"));
    document.setView(app::ScoreDocument::View::Both);
    // The harmonic of the sixth string's fifth fret sounds that of the fifth's seventh.
    core::Song working = *document.editedSong();
    core::Note note{.pitch = core::Pitch::fromMidi(45),
                    .position = core::FretPosition{.string = 6, .fret = 5}};
    note.effects.harmonic = {.kind = core::HarmonicKind::Natural, .fretTenths = 50};
    working.track(0).staff(0).measure(0).voices[0].beats = {
        core::Beat{.duration = core::Duration(core::NoteValue::Whole), .notes = {note}}};
    REQUIRE(
        document.executeEdit(core::replaceMeasures(*document.editedSong(), working, "Harmonic")));
    waitForPage(document);
    const auto notes = notation::scoreNotes(*document.page(0), *document.editedSong());
    const auto number = std::ranges::find_if(notes, &notation::ScoreNote::tablature);
    REQUIRE(number != notes.end());
    const QPointF at(number->centre.x, number->centre.y);
    const QVariantMap up = tools.drag(&document, 0, at, at - QPointF(0, number->space), true, true);
    const QString label = up.value(QStringLiteral("label")).toString();
    INFO(label.toStdString());
    waitForPage(document);
    const core::Note& moved =
        document.editedSong()->track(0).staff(0).measure(0).voices[0].beats[0].notes[0];
    REQUIRE(moved.position == core::FretPosition{.string = 5, .fret = 7});
    CHECK(label.contains(app::ScoreNotePicker::tr(" · String %1, fret %2").arg(5).arg(7)));
}

TEST_CASE("app.score a note is named as its staff writes it, under an octave line too") {
    using namespace ghostnote;
    app::ScoreDocument document;
    document.newSong(QStringLiteral("electric-guitar"));
    core::Song song = *document.editedSong();
    std::vector<core::Beat>& beats = song.track(0).staff(0).measure(0).voices[0].beats;
    beats = {core::Beat{.duration = core::Duration(core::NoteValue::Whole),
                        .notes = {core::Note{.pitch = core::Pitch::fromMidi(76)}}}};
    // A guitar is written an octave over where it sounds.
    CHECK(app::writtenName(song, {}) == QStringLiteral("E6"));
    beats[0].effects.ottava = core::Ottava::Alta;
    CHECK(app::writtenName(song, {}) == QStringLiteral("E5"));
}

TEST_CASE("app.alt dragging empty space inserts a copy before the destination") {
    using namespace ghostnote;
    app::ScoreDocument document;
    app::ScoreNotePicker tools;
    document.newSong(QStringLiteral("electric-guitar"));
    document.addRollNoteAt(0, 0, 0, 0, 0, 1, 64);
    document.insertMeasure(true);
    waitForPage(document);
    const int count = document.measureCount();
    const auto source = document.measureBox(0, 0).center();
    const auto destination = document.measureBox(0, 1).center();
    CHECK(tools.copyMeasure(&document, 0, source, source, true).isEmpty());
    REQUIRE(document.measureCount() == count);
    const auto plan = tools.copyMeasure(&document, 0, source, destination, false);
    CHECK_FALSE(plan.value(QStringLiteral("label")).toString().isEmpty());
    REQUIRE(document.measureCount() == count);
    CHECK(tools.copyMeasure(&document, 0, source, destination, true) == plan);
    REQUIRE(document.measureCount() == count + 1);
    const auto& staff = document.editedSong()->track(0).staff(0);
    REQUIRE(staff.measure(1).voices[0].beats == staff.measure(0).voices[0].beats);
    document.undo();
    REQUIRE(document.measureCount() == count);
}

TEST_CASE("app.score properties change just the picked chord note") {
    using namespace ghostnote;
    app::ScoreDocument doc;
    app::CaretEditor editor;
    editor.setDocument(&doc);
    doc.newSong(QStringLiteral("electric-guitar"));
    doc.addRollNoteAt(0, 0, 0, 0, 0, 1, 64);
    doc.addRollNoteAt(0, 0, 0, 0, 0, 1, 67);
    waitForPage(doc);
    const auto chord = [&] {
        return doc.editedSong()->track(0).staff(0).measure(0).voices[0].beats.front().notes;
    };
    const auto before = chord();
    REQUIRE(before.size() == 2);
    doc.selectRollNote(0, 0, 0, 0, 0, 0, false, false);
    editor.toggleEffect(static_cast<int>(core::NoteEffect::Staccato));
    CHECK(chord()[0].effects.staccato);
    CHECK(chord()[1] == before[1]);
    doc.undo();
    CHECK(chord() == before);
    doc.selectRollNote(0, 0, 0, 0, 0, 0, false, false);
    editor.setNoteDynamic(static_cast<int>(core::Dynamic::FF));
    CHECK(chord()[0].effects.dynamic == core::Dynamic::FF);
    CHECK(chord()[1] == before[1]);
}

TEST_CASE("app.score horizontal drag keeps pitch across a measure and rejects collisions") {
    using namespace ghostnote;
    app::ScoreDocument doc;
    app::ScoreNotePicker tools;
    doc.newSong(QStringLiteral("electric-guitar"));
    doc.setMeasureCount(3);
    doc.setView(app::ScoreDocument::View::Standard);
    doc.addRollNoteAt(0, 0, 0, 0, 0, 1, 64);
    doc.addRollNoteAt(0, 0, 2, 0, 0, 1, 64);
    waitForPage(doc);
    const auto targets = notation::scoreNotes(*doc.page(0), *doc.editedSong());
    REQUIRE(targets.size() == 2);
    const QPointF first(targets[0].centre.x, targets[0].centre.y);
    const QPointF last(targets[1].centre.x, targets[1].centre.y);
    CHECK(tools.drag(&doc, 0, first, last, false, false).value(QStringLiteral("invalid")).toBool());
    const auto to = doc.measureBox(0, 1).center();
    const auto plan = tools.drag(&doc, 0, first, to, false, false);
    REQUIRE(plan.value(QStringLiteral("key")).toInt() == 64);
    tools.drag(&doc, 0, first, to, false, true);
    waitForPage(doc);
    CHECK(doc.editedSong()
              ->track(0)
              .staff(0)
              .measure(1)
              .voices[0]
              .beats.front()
              .notes.front()
              .pitch.midiNumber() == 64);
    doc.undo();
    CHECK(doc.editedSong()->track(0).staff(0).measure(1).voices[0].beats.empty());
}

TEST_CASE("app.score horizontal drag may land on the beats the note leaves") {
    using namespace ghostnote;
    app::ScoreDocument doc;
    app::ScoreNotePicker tools;
    doc.newSong(QStringLiteral("electric-guitar"));
    doc.setView(app::ScoreDocument::View::Standard);
    // A quarter rest, then a half note: one beat back, it covers its old start.
    doc.addRollNoteAt(0, 0, 0, 0, 1, 4, 64);
    doc.resizeRollNote(0, 0, 0, 0, 1, 0, 1, 2);
    const bool chord = GENERATE(false, true);
    if (chord) {
        doc.addRollNoteAt(0, 0, 0, 0, 1, 4, 67);
    }
    waitForPage(doc);
    const auto beats = [&]() -> const std::vector<core::Beat>& {
        return doc.editedSong()->track(0).staff(0).measure(0).voices[0].beats;
    };
    REQUIRE(beats().size() >= 2);
    REQUIRE(beats()[0].isRest());
    REQUIRE(beats()[1].notes.size() == (chord ? 2 : 1));
    REQUIRE(beats()[1].duration.length() == core::Fraction(1, 2));

    const auto page = doc.page(0);
    const auto notes = notation::scoreNotes(*page, *doc.editedSong());
    const auto rest =
        std::ranges::find(page->glyphs, notation::Role::Rest, &notation::GlyphItem::role);
    REQUIRE_FALSE(notes.empty());
    REQUIRE(rest != page->glyphs.end());
    const QPointF from(notes.front().centre.x, notes.front().centre.y);
    const QPointF to(rest->origin.x + 0.6, from.y());

    const auto plan = tools.drag(&doc, 0, from, to, false, false);
    if (chord) {
        // The other note of the chord stays there, an attack in the way.
        CHECK(plan.value(QStringLiteral("invalid")).toBool());
        return;
    }
    CHECK_FALSE(plan.value(QStringLiteral("invalid")).toBool());
    tools.drag(&doc, 0, from, to, false, true);
    waitForPage(doc);
    REQUIRE_FALSE(beats()[0].isRest());
    CHECK(beats()[0].duration.length() == core::Fraction(1, 2));
    CHECK(beats()[0].notes.front().pitch.midiNumber() == 64);
}

TEST_CASE("app.a drum dragged up a line goes to the lane over that of its stroke") {
    using namespace ghostnote;
    app::ScoreDocument doc;
    app::ScoreNotePicker tools;
    doc.newSong(QStringLiteral("drum-kit"));
    waitForPage(doc);
    // A half-open hat: written with the closed one, it sounds the open one's key.
    doc.moveCaret(app::ScoreDocument::CaretMove::StringDown);
    doc.typeDigit(2);
    waitForPage(doc);
    const auto hit = [&] {
        return doc.editedSong()->track(0).staff(0).measure(0).voices[0].beats.front().notes.at(0);
    };
    REQUIRE(core::drumLane(hit()) == 2);
    REQUIRE(core::drumLaneOf(hit().pitch.midiNumber()) != 2);
    const auto notes = notation::scoreNotes(*doc.page(0), *doc.editedSong());
    REQUIRE_FALSE(notes.empty());
    const QPointF from(notes.front().centre.x, notes.front().centre.y);
    const QPointF up = from - QPointF(0, notes.front().space);
    const double staffTop = doc.page(0)->staves.front().y;
    const QVariantMap shown = tools.drag(&doc, 0, from, up, true, false);
    CHECK(shown.value(QStringLiteral("key")).toInt() == core::drumLaneKeyAt(1));
    // It is named by its piece, before and after, and drawn where it goes.
    const auto nameOf = [](int id) {
        return QString::fromUtf8(core::drumSound(id).name);
    };
    CHECK(tools.under(&doc, 0, from, 1.0).value(QStringLiteral("name")).toString() ==
          nameOf(core::drumId(hit())));
    CHECK(shown.value(QStringLiteral("label")).toString() == nameOf(core::drumLaneKeyAt(1)));
    tools.drag(&doc, 0, from, up, true, true);
    CHECK(core::drumLane(hit()) == 1);
    waitForPage(doc);
    const auto moved = notation::scoreNotes(*doc.page(0), *doc.editedSong());
    // On its staff, which the page lets down for it.
    CHECK(std::abs((moved.front().centre.y - doc.page(0)->staves.front().y) -
                   (shown.value(QStringLiteral("at")).toPointF().y() - staffTop)) < 0.01);
}

TEST_CASE("app.a half-open hat dragged down a line is the open one of the lane under it") {
    using namespace ghostnote;
    app::ScoreDocument doc;
    app::ScoreNotePicker tools;
    doc.newSong(QStringLiteral("drum-kit"));
    waitForPage(doc);
    doc.moveCaret(app::ScoreDocument::CaretMove::StringDown);
    doc.typeDigit(2);
    waitForPage(doc);
    const auto hit = [&] {
        return doc.editedSong()->track(0).staff(0).measure(0).voices[0].beats.front().notes.at(0);
    };
    REQUIRE(core::drumId(hit()) == 92);
    const auto notes = notation::scoreNotes(*doc.page(0), *doc.editedSong());
    REQUIRE_FALSE(notes.empty());
    const QPointF from(notes.front().centre.x, notes.front().centre.y);
    const QPointF down = from + QPointF(0, notes.front().space);
    // Both sound one key: only the stroke changes.
    CHECK(tools.drag(&doc, 0, from, down, true, false).value(QStringLiteral("key")).toInt() ==
          core::drumLaneKeyAt(3));
    CHECK(core::drumId(hit()) == 92);
    tools.drag(&doc, 0, from, down, true, true);
    CHECK(core::drumId(hit()) == core::drumLaneKeyAt(3));
    CHECK(core::drumLane(hit()) == 3);
}

TEST_CASE("app.dragging a note of the selection takes all of it, as the preview says") {
    using namespace ghostnote;
    app::ScoreDocument doc;
    app::ScoreNotePicker tools;
    doc.newSong(QStringLiteral("electric-guitar"));
    doc.setMeasureCount(2);
    doc.setView(app::ScoreDocument::View::Standard);
    doc.addRollNoteAt(0, 0, 0, 0, 0, 1, 64);
    doc.addRollNoteAt(0, 0, 0, 0, 1, 4, 67);
    waitForPage(doc);
    const auto keys = [&](std::size_t measure) {
        std::vector<int> found;
        for (const auto& beat :
             doc.editedSong()->track(0).staff(0).measure(measure).voices[0].beats) {
            for (const auto& note : beat.notes) {
                found.push_back(note.pitch.midiNumber());
            }
        }
        return found;
    };
    const auto notes = notation::scoreNotes(*doc.page(0), *doc.editedSong());
    REQUIRE(notes.size() == 2);
    doc.setRollSelection({notes[0].ref, notes[1].ref});
    const QPointF first(notes[0].centre.x, notes[0].centre.y);
    const QPointF up = first - QPointF(0, notes[0].space * 2); // on the B, two lines up
    CHECK(tools.drag(&doc, 0, first, up, true, false).value(QStringLiteral("key")).toInt() == 71);
    CHECK(keys(0) == std::vector{64, 67});
    tools.drag(&doc, 0, first, up, true, true);
    CHECK(keys(0) == std::vector{71, 74});
    CHECK(doc.rollSelectionCount() == 2);
    doc.undo();
    CHECK(keys(0) == std::vector{64, 67});

    // Copied to the next measure, the copies are what is selected.
    waitForPage(doc);
    const auto to = doc.measureBox(0, 1).center();
    doc.setRollSelection({notes[0].ref, notes[1].ref});
    tools.drag(&doc, 0, first, to, false, true, true);
    CHECK(keys(0) == std::vector{64, 67});
    CHECK(keys(1) == std::vector{64, 67});
    REQUIRE(doc.rollSelectionCount() == 2);
    CHECK(doc.rollSelection().front().measure == 1);
    CHECK(doc.undoName() == app::ScoreDocument::tr("Copy notes"));
}

TEST_CASE("app.score copying a range inserts all its measures in one step") {
    using namespace ghostnote;
    app::ScoreDocument doc;
    app::ScoreNotePicker tools;
    doc.newSong(QStringLiteral("electric-guitar"));
    doc.setMeasureCount(4);
    doc.addRollNoteAt(0, 0, 0, 0, 0, 1, 64);
    doc.addRollNoteAt(0, 0, 0, 0, 0, 1, 67);
    app::CaretEditor editor;
    editor.setDocument(&doc);
    doc.selectRollNote(0, 0, 0, 0, 0, 0, false, false);
    editor.toggleEffect(static_cast<int>(core::NoteEffect::Accent));
    waitForPage(doc);
    const auto& song = *doc.editedSong();
    const auto before = song.track(0).staff(0).measure(0);
    doc.caretToMeasure(0);
    doc.extendSelection(1);
    // Over the measures it copies it says it cannot, before and as it is dropped.
    QStringList refused;
    QObject::connect(&doc, &app::ScoreDocument::editFailed,
                     [&refused](const QString& why) { refused.append(why); });
    const auto over = tools.copyRange(&doc, 0, 1, false);
    CHECK(over.value(QStringLiteral("invalid")).toBool());
    CHECK(refused.isEmpty());
    CHECK(tools.copyRange(&doc, 0, 1, true) == over);
    CHECK(refused == QStringList{over.value(QStringLiteral("label")).toString()});
    CHECK(doc.measureCount() == 4);

    CHECK_FALSE(tools.copyRange(&doc, 1, 3, false).contains(QStringLiteral("invalid")));
    CHECK(doc.measureCount() == 4);
    tools.copyRange(&doc, 1, 3, true);
    CHECK(doc.measureCount() == 6);
    CHECK(doc.editedSong()->track(0).staff(0).measure(3).voices == before.voices);
    doc.undo();
    CHECK(doc.measureCount() == 4);
}

TEST_CASE("app.score panels hear once of a selection made in many steps") {
    using namespace ghostnote;
    app::ScoreDocument doc;
    doc.newSong(QStringLiteral("electric-guitar"));
    doc.setMeasureCount(4);
    waitForPage(doc);
    int told = 0;
    QObject::connect(&doc, &app::ScoreDocument::editPlaceChanged, &doc, [&] { ++told; });
    doc.holdEditPlace(true);
    doc.holdEditPlace(false);
    CHECK(told == 0); // nothing moved
    doc.holdEditPlace(true);
    doc.extendSelection(1);
    doc.extendSelection(1);
    doc.extendSelection(1);
    CHECK(told == 0);
    doc.holdEditPlace(false);
    CHECK(told == 1);
    doc.extendSelection(-1);
    CHECK(told > 1);
}
