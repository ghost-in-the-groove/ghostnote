// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/score_notes.hpp>

#include "score_document.hpp"
#include "score_gestures.hpp"
#include "songs_to_edit.hpp"
#include <QPointF>
#include <QRectF>
#include <QStringList>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <vector>

using ghostnote::app::ScoreDocument;
using ghostnote::app::testing::SongToEdit;

TEST_CASE("Score gestures select one measure and extend across the original anchor") {
    SongToEdit song("new");
    auto& score = song.score;
    ghostnote::app::ScoreGestures gestures;
    gestures.setDocument(&score);
    REQUIRE(song.laidOut());
    const QRectF box = score.measureBox(0, 2);
    REQUIRE(box.isValid());
    CHECK(gestures.measureUnder(0, box.center().x(), box.center().y()) == 2);
    CHECK(gestures.measureUnder(-1, 0, 0) == -1);
    const auto numbers = gestures.measureNumbers(0);
    REQUIRE(numbers.size() >= 4);
    const auto third = numbers.at(2).toMap();
    CHECK(third.value(QStringLiteral("number")).toInt() == 3);
    // Over the barline the measure starts at.
    CHECK(std::abs(third.value(QStringLiteral("x")).toDouble() - box.left()) < 0.2);
    CHECK(third.value(QStringLiteral("y")).toDouble() < box.top());
    // The loop's row goes over them, as wide as the measure.
    const QRectF place = gestures.loopSpans(0, 2, 2).value(0).toRectF();
    CHECK(place.left() == box.left());
    CHECK(place.width() == box.width());
    CHECK(place.bottom() < gestures.systemInk(0, 2).top());
    CHECK(place.bottom() < third.value(QStringLiteral("y")).toDouble() - 1.0);
    CHECK(gestures.loopSpans(0, -1, -1).value(0).toRectF().isEmpty());
    CHECK(gestures.loopSpans(0, 999, 999).value(0).toRectF().isEmpty());
    const QVariantList spans = gestures.loopSpans(0, 0, score.measureCount() - 1);
    REQUIRE_FALSE(spans.isEmpty());
    CHECK(spans.front().toRectF().left() == score.measureBox(0, 0).left());
    gestures.selectMeasure(score.measureCount() - 1, false);
    CHECK(score.selectionFirst() == score.measureCount() - 1);
    gestures.selectMeasure(2, false);
    REQUIRE(score.hasSelection());
    CHECK(score.selectionFirst() == 2);
    CHECK(score.selectionLast() == 2);
    gestures.selectMeasure(0, true);
    CHECK(score.selectionFirst() == 0);
    CHECK(score.selectionLast() == 2);
    gestures.selectMeasure(3, true);
    CHECK(score.selectionFirst() == 2);
    CHECK(score.selectionLast() == 3);
    gestures.groupMeasures(0);
    REQUIRE(song.laidOut());
    CHECK(score.caretBreak() == static_cast<int>(ScoreDocument::Break::Keep));
    score.undo();
    REQUIRE(song.laidOut());
    CHECK_FALSE(score.modified());
}

namespace {

// A guitar song with four quarter notes in each of its first two measures, on
// a staff and its tablature.
struct Quarters : SongToEdit {
    ghostnote::app::ScoreGestures gestures;

    Quarters() : SongToEdit("new") {
        score.setView(ScoreDocument::View::Both);
        for (int measure = 0; measure < 2; ++measure) {
            for (int beat = 0; beat < 4; ++beat) {
                score.addRollNoteAt(0, 0, measure, 0, beat, 4, 64 + beat);
            }
        }
        score.clearSelection();
        REQUIRE(laidOut());
        gestures.setDocument(&score);
    }
    // The middle of a note on the notation or on the tablature.
    [[nodiscard]] QPointF note(std::size_t measure, std::size_t beat, bool tablature,
                               std::size_t voice = 0) const {
        std::optional<QPointF> found;
        for (const auto& each :
             ghostnote::notation::scoreNotes(*score.page(0), *score.editedSong())) {
            // The tablature is the lower of the two.
            if (each.ref.measure == measure && each.ref.voice == voice && each.ref.beat == beat &&
                (!found || (each.centre.y > found->y()) == tablature)) {
                found = QPointF(each.centre.x, each.centre.y);
            }
        }
        REQUIRE(found);
        return *found;
    }
    // The beats selected, as "measure.beat".
    [[nodiscard]] QStringList beats() const {
        QStringList list;
        for (const auto& ref : score.rollSelection()) {
            list.append(QString::number(ref.measure) + QLatin1Char('.') +
                        QString::number(ref.beat));
        }
        return list;
    }
};

} // namespace

TEST_CASE("Score gestures: a drag inside a staff selects beats as text is") {
    Quarters song;
    auto& score = song.score;
    auto& gestures = song.gestures;
    const QPointF second = song.note(0, 1, true);
    const QPointF third = song.note(0, 2, true);
    REQUIRE(gestures.onStaff(0, second.x(), second.y()));
    REQUIRE(gestures.onStaff(0, second.x(), song.note(0, 1, false).y()));
    const QRectF ink = gestures.systemInk(0, 0);
    // Between the notation and its tablature too, but not outside them.
    const double between = (song.note(0, 1, false).y() + second.y()) / 2;
    CHECK(gestures.onStaff(0, second.x(), between));
    CHECK_FALSE(gestures.onStaff(0, second.x(), ink.top() - 4.0));
    CHECK_FALSE(gestures.onStaff(0, 0.5, second.y()));

    // From before the second to after the third, and back the same.
    const QPointF from = second - QPointF(1.0, 0.0);
    const QPointF to = third + QPointF(1.0, 0.0);
    gestures.selectBeats(0, from, 0, to);
    CHECK(gestures.hasBeats());
    CHECK(song.beats() == QStringList{"0.1", "0.2"});
    CHECK(score.caretMeasure() == 0);
    CHECK(gestures.covers(0));
    CHECK_FALSE(gestures.covers(1));
    const int revision = gestures.beatsRevision();
    gestures.selectBeats(0, from, 0, to + QPointF(0.1, 0.0));
    CHECK(gestures.beatsRevision() == revision); // the same ones: nothing to draw again
    gestures.selectBeats(0, to, 0, from);
    CHECK(song.beats() == QStringList{"0.1", "0.2"});

    // One wash over the staff and its tablature, ending between the notes.
    const QVariantList areas = gestures.selectedAreas(0);
    REQUIRE(areas.size() == 1);
    const QRectF area = areas.front().toMap().value(QStringLiteral("area")).toRectF();
    CHECK(areas.front().toMap().value(QStringLiteral("first")).toBool());
    CHECK(areas.front().toMap().value(QStringLiteral("last")).toBool());
    CHECK(area.left() > song.note(0, 0, true).x());
    CHECK(area.left() < second.x());
    CHECK(area.right() > third.x());
    CHECK(area.right() < song.note(0, 3, true).x());
    CHECK(area.top() < song.note(0, 1, false).y());
    CHECK(area.bottom() > third.y());

    // Over a barline, some of each measure.
    gestures.selectBeats(0, song.note(0, 3, true) - QPointF(1.0, 0.0), 0,
                         song.note(1, 0, true) + QPointF(1.0, 0.0));
    CHECK(song.beats() == QStringList{"0.3", "1.0"});
    CHECK(gestures.covers(1));

    // Every beat of a measure is the measure.
    gestures.selectBeats(0, song.note(0, 0, true) - QPointF(1.0, 0.0), 0,
                         song.note(0, 3, true) + QPointF(1.0, 0.0));
    CHECK_FALSE(gestures.hasBeats());
    CHECK(score.selectionFirst() == 0);
    CHECK(score.selectionLast() == 0);
    REQUIRE(gestures.selectedAreas(0).size() == 1);

    // Nothing between two beats.
    gestures.selectBeats(0, second + QPointF(0.2, 0.0), 0, second + QPointF(0.4, 0.0));
    CHECK_FALSE(gestures.hasBeats());
    CHECK_FALSE(score.hasSelection());
    CHECK(gestures.selectedAreas(0).isEmpty());
}

TEST_CASE("Score gestures: what is selected is a passage to loop, its rests included") {
    Quarters song;
    auto& score = song.score;
    auto& gestures = song.gestures;
    const double quarter = score.duration() / score.measureCount() / 4;
    const auto plays = [&](double from, double to) {
        const QVariantList span = gestures.passage();
        return span.size() == 2 && std::abs(span[0].toDouble() - from * quarter) < 1e-6 &&
               std::abs(span[1].toDouble() - to * quarter) < 1e-6;
    };
    const auto select = [&](QPointF first, QPointF last) {
        gestures.selectBeats(0, first - QPointF(1.0, 0.0), 0, last + QPointF(1.0, 0.0));
    };
    CHECK(gestures.passage().isEmpty());
    select(song.note(0, 1, true), song.note(0, 2, true));
    CHECK(plays(1, 3));
    select(song.note(0, 2, true), song.note(1, 0, true));
    CHECK(plays(2, 5));
    // Whole measures.
    select(song.note(0, 0, true), song.note(0, 3, true));
    REQUIRE(score.hasSelection());
    CHECK(plays(0, 4));
    // Up to the end of the rest, which has no note to select.
    const double y = song.note(0, 0, true).y();
    select(song.note(1, 3, true), QPointF(score.measureBox(0, 2).center().x(), y));
    CHECK(plays(7, 12));
    // One beat is no group.
    select(song.note(0, 1, true), song.note(0, 1, true));
    REQUIRE(gestures.hasBeats());
    CHECK(gestures.passage().isEmpty());

    // Notes chosen one by one, whatever lies between them.
    score.clearSelection();
    CHECK(gestures.passage().isEmpty());
    score.setRollSelection({{0, 0, 0, 0, 1, 0}});
    CHECK(gestures.passage().isEmpty());
    score.setRollSelection({{0, 0, 0, 0, 1, 0}, {0, 0, 1, 0, 1, 0}});
    CHECK(plays(1, 6));
    // It keeps its place as the song is played slower.
    score.setSpeed(50);
    REQUIRE(song.laidOut());
    CHECK(plays(2, 12));
}

TEST_CASE("Score gestures: the loop's band goes from its first beat to the end of its last") {
    Quarters song;
    const double quarter = song.score.duration() / song.score.measureCount() / 4;
    const auto band = [&](double from, double to) {
        return song.gestures.loopSpans(0, 0, 1, from * quarter, to * quarter).value(0).toRectF();
    };
    const QRectF whole = song.gestures.loopSpans(0, 0, 1).value(0).toRectF();
    REQUIRE_FALSE(whole.isEmpty());
    CHECK(band(0, 8) == whole);
    // From the second beat of measure 1 up to the third of measure 2.
    const QRectF part = band(1, 6);
    CHECK(part.left() > song.note(0, 0, true).x());
    CHECK(part.left() < song.note(0, 1, true).x());
    CHECK(part.right() > song.note(1, 1, true).x());
    CHECK(part.right() < song.note(1, 2, true).x());
    CHECK(part.top() == whole.top());
    // Inside one measure.
    const QRectF one = song.gestures.loopSpans(0, 0, 0, quarter, 3 * quarter).value(0).toRectF();
    CHECK(one.left() == part.left());
    CHECK(one.right() < song.note(0, 3, true).x());
    CHECK(one.right() > song.note(0, 2, true).x());
}

TEST_CASE("Score gestures: beats selected are let go with their notes") {
    Quarters song;
    auto& gestures = song.gestures;
    const auto select = [&] {
        gestures.selectBeats(0, song.note(0, 1, true) - QPointF(1.0, 0.0), 0,
                             song.note(0, 2, true) + QPointF(1.0, 0.0));
        REQUIRE(gestures.hasBeats());
    };
    select();
    CHECK(gestures.clearBeats());
    CHECK_FALSE(song.score.hasRollSelection());
    CHECK_FALSE(gestures.clearBeats());
    select();
    song.score.caretToMeasure(1);
    CHECK_FALSE(gestures.hasBeats());
    select();
    song.score.clearSelection();
    CHECK_FALSE(gestures.hasBeats());

    // The rests of an empty measure are beats too, with no note to select.
    const QRectF empty = song.score.measureBox(0, 2);
    const double y = song.note(0, 0, true).y();
    gestures.selectBeats(0, song.note(1, 3, true) - QPointF(1.0, 0.0), 0,
                         QPointF(empty.center().x() + 1.0, y));
    CHECK(gestures.covers(2));
    CHECK(song.beats() == QStringList{"1.3"});
}

TEST_CASE("Score gestures: the area over beats selected keeps to them as their lengths change") {
    Quarters song;
    auto& gestures = song.gestures;
    const auto keepsToThem = [&] {
        REQUIRE(song.laidOut());
        REQUIRE(gestures.hasBeats());
        const QVariantList areas = gestures.selectedAreas(0);
        REQUIRE(areas.size() == 1);
        const QRectF area = areas.front().toMap().value(QStringLiteral("area")).toRectF();
        CHECK(area.left() > song.note(0, 0, true).x());
        CHECK(area.left() < song.note(0, 1, true).x());
        CHECK(area.right() > song.note(0, 2, true).x());
        CHECK(area.right() < song.note(0, 3, true).x());
    };
    gestures.selectBeats(0, song.note(0, 1, true) - QPointF(1.0, 0.0), 0,
                         song.note(0, 2, true) + QPointF(1.0, 0.0));
    keepsToThem();
    song.score.setInputValue(8);
    CHECK(song.beats() == QStringList{"0.1", "0.2"});
    keepsToThem();
    song.score.toggleDot();
    keepsToThem();
}

TEST_CASE("Score gestures: the area over beats of two voices ends after the last of either") {
    Quarters song;
    auto& gestures = song.gestures;
    song.score.addRollNoteAt(0, 0, 0, 1, 0, 1, 45, 2);
    song.score.addRollNoteAt(0, 0, 0, 1, 1, 2, 45, 2);
    song.score.clearSelection();
    REQUIRE(song.laidOut());
    gestures.selectBeats(0, song.note(0, 1, true) - QPointF(1.0, 0.0), 0,
                         song.note(0, 2, true) + QPointF(1.0, 0.0));
    REQUIRE(song.beats() == QStringList{"0.1", "0.2", "0.1"});
    // The first voice's third beat comes forward; the half before the second's
    // note is not selected, so that one stays.
    song.score.setInputValue(8);
    REQUIRE(song.laidOut());
    REQUIRE(gestures.hasBeats());
    REQUIRE(song.note(0, 2, true).x() < song.note(0, 1, true, 1).x());
    const QVariantList areas = gestures.selectedAreas(0);
    REQUIRE(areas.size() == 1);
    const QRectF area = areas.front().toMap().value(QStringLiteral("area")).toRectF();
    CHECK(area.left() > song.note(0, 0, true).x());
    CHECK(area.left() < song.note(0, 1, true).x());
    CHECK(area.right() > song.note(0, 1, true, 1).x());
}

TEST_CASE("Score gestures: Delete empties the measures a drag took whole") {
    Quarters song;
    auto& score = song.score;
    const auto sounding = [&](std::size_t measure) {
        int notes = 0;
        for (const auto& beat :
             score.song()->track(0).staff(0).measure(measure).voices.front().beats) {
            notes += static_cast<int>(beat.notes.size());
        }
        return notes;
    };
    REQUIRE(sounding(0) == 4);
    song.gestures.selectBeats(0, song.note(0, 0, true) - QPointF(1.0, 0.0), 0,
                              song.note(0, 3, true) + QPointF(1.0, 0.0));
    REQUIRE(score.hasSelection());
    song.editor.deleteAtCaret();
    REQUIRE(song.laidOut());
    CHECK(sounding(0) == 0);
    CHECK(sounding(1) == 4);
    CHECK(score.selectionFirst() == 0); // still selected, as after any edit of measures
    CHECK(score.selectionLast() == 0);
    // Nothing left there, and nothing else goes.
    const auto emptied = score.song();
    song.editor.deleteAtCaret();
    CHECK(*score.song() == *emptied);
    score.undo();
    REQUIRE(song.laidOut());
    CHECK(sounding(0) == 4);
}

TEST_CASE(
    "Score gestures: a drag over whole measures leaves the caret at their start, on its staff") {
    Quarters song;
    auto& score = song.score;
    score.addTrack(QStringLiteral("electric-bass"));
    REQUIRE(song.laidOut());
    score.addRollNoteAt(1, 0, 0, 0, 0, 3, 40);
    score.setTrack(ScoreDocument::kAllTracks);
    score.caretToNote(0, 0, 3, 0, 0, 1);
    REQUIRE(song.laidOut());
    const auto page = score.page(0);
    const ghostnote::notation::StaffBox* bass = nullptr;
    for (const auto& staff : page->staves) {
        bass = bass == nullptr && staff.track == 1 ? &staff : bass;
    }
    REQUIRE(bass != nullptr);
    const double y = bass->y + bass->height / 2;
    const QRectF first = score.measureBox(0, 0);
    const QRectF second = score.measureBox(0, 1);
    const auto check = [&] {
        CHECK(score.selectionFirst() == 0);
        CHECK(score.selectionLast() == 1);
        CHECK(score.caret().track == 1);
        CHECK(score.caretMeasure() == 0);
    };
    const QPointF left(first.left() + 0.5, y);
    const QPointF right(second.right() - 0.5, y);
    song.gestures.selectBeats(0, left, 0, right);
    check();
    // The same measures, chosen before from another staff.
    score.caretToNote(0, 0, 0, 0, 0, 1);
    song.gestures.selectMeasure(0, false);
    song.gestures.selectMeasure(1, true);
    REQUIRE(score.caret().track == 0);
    song.gestures.selectBeats(0, right, 0, left);
    check();

    // Every track shown has its measures emptied, as they are copied.
    song.editor.deleteAtCaret();
    REQUIRE(song.laidOut());
    for (const std::size_t track : {0U, 1U}) {
        CHECK(score.song()
                  ->track(track)
                  .staff(0)
                  .measure(0)
                  .voices.front()
                  .beats.front()
                  .notes.empty());
    }
    score.undo();
    score.setTrack(1);
    score.selectAll();
    song.editor.deleteAtCaret();
    REQUIRE(song.laidOut());
    CHECK_FALSE(
        score.song()->track(0).staff(0).measure(0).voices.front().beats.front().notes.empty());
}

TEST_CASE("Score gestures: a duration or an effect goes on a measure taken whole as on its beats") {
    Quarters song;
    auto& score = song.score;
    score.addTrack(QStringLiteral("electric-bass"));
    score.setTrack(ScoreDocument::kAllTracks);
    score.addRollNoteAt(1, 0, 0, 0, 0, 1, 40);
    REQUIRE(song.laidOut());
    using ghostnote::core::Beat;
    using ghostnote::core::NoteValue;
    const auto each = [&score](std::size_t track, std::size_t measure, const auto& has) {
        const auto& beats = score.song()->track(track).staff(0).measure(measure).voices[0].beats;
        return !beats.empty() && std::ranges::all_of(beats, has);
    };
    const auto lasts = [](NoteValue value) {
        return [value](const Beat& beat) {
            return beat.isRest() || beat.duration.value() == value;
        };
    };
    const auto muted = [](const Beat& beat) {
        return !beat.isRest() && beat.notes[0].effects.palmMute;
    };
    // The bass has a note under the first one: the second says how high to drag.
    song.gestures.selectBeats(0,
                              QPointF(song.note(0, 0, true).x() - 1.0, song.note(0, 1, true).y()),
                              0, song.note(0, 3, true) + QPointF(1.0, 0.0));
    REQUIRE(score.hasSelection());
    REQUIRE(score.caretTrack() == 0);

    score.setInputValue(8);
    CHECK(each(0, 0, lasts(NoteValue::Eighth)));
    CHECK(each(0, 1, lasts(NoteValue::Quarter)));
    CHECK(each(1, 0, lasts(NoteValue::Quarter))); // the track dragged over alone
    CHECK(score.inputValue() == 8);
    CHECK(score.selectionFirst() == 0); // still selected
    CHECK(score.selectionLast() == 0);
    score.toggleDot();
    CHECK(each(0, 0, [](const Beat& beat) { return beat.duration.dots() == 1; }));
    score.undo();
    score.undo(); // one step each
    CHECK(each(0, 0, lasts(NoteValue::Quarter)));

    score.shorterDuration();
    CHECK(each(0, 0, lasts(NoteValue::Eighth)));
    CHECK(score.hasSelection());
    score.undo();

    song.editor.toggleEffect(song.editor.effectForKey(QStringLiteral("P")));
    CHECK(each(0, 0, muted));
    CHECK_FALSE(each(0, 1, muted));
    song.editor.toggleEffect(song.editor.effectForKey(QStringLiteral("P")));
    CHECK_FALSE(
        std::ranges::any_of(score.song()->track(0).staff(0).measure(0).voices[0].beats, muted));

    // A digit is typed at the caret alone.
    const auto before = score.song()->track(0).staff(0).measure(0).voices[0].beats;
    score.typeDigit(9);
    const auto& after = score.song()->track(0).staff(0).measure(0).voices[0].beats;
    REQUIRE(after.size() == before.size());
    CHECK(after[0] != before[0]);
    CHECK(std::equal(after.begin() + 1, after.end(), before.begin() + 1));
}

TEST_CASE("Score gestures: a digit typed over pasted measures takes the next length alone") {
    Quarters song;
    auto& score = song.score;
    using ghostnote::core::NoteValue;
    const auto lengths = [&score](std::size_t measure) {
        std::vector<NoteValue> values;
        for (const auto& beat : score.song()->track(0).staff(0).measure(measure).voices[0].beats) {
            values.push_back(beat.duration.value());
        }
        return values;
    };
    const std::vector<NoteValue> quarters(4, NoteValue::Quarter);
    score.caretToMeasure(0);
    score.copy();
    score.caretToMeasure(2);
    score.paste(false);
    REQUIRE(score.hasSelection());
    REQUIRE(lengths(2) == quarters);
    int announced = 0;
    QObject::connect(&score, &ScoreDocument::selectionChanged, [&] { ++announced; });
    score.typeDigit(9);
    CHECK_FALSE(score.hasSelection());
    CHECK(announced > 0);
    score.shorterDuration();
    std::vector<NoteValue> firstShort = quarters;
    firstShort.front() = NoteValue::Eighth;
    CHECK(lengths(2) == firstShort);
    CHECK(lengths(0) == quarters);

    // All selected, then a fret, a note name, a rest or a fret clicked.
    const std::vector<std::function<void()>> typed{
        [&] { score.typeDigit(7); }, [&] { song.editor.typeNoteName(0, false); },
        [&] { song.editor.insertRest(); }, [&] { song.editor.toggleInstrumentNote(6, 3, 43); }};
    for (std::size_t i = 0; i < typed.size(); ++i) {
        CAPTURE(i);
        score.selectAll();
        announced = 0;
        typed[i]();
        CHECK_FALSE(score.hasSelection());
        CHECK(announced > 0);
        score.setInputValue(8);
        CHECK(lengths(1) == quarters);
    }

    // What is not typed keeps them.
    score.selectAll();
    score.copy();
    song.editor.toggleEffect(song.editor.effectForKey(QStringLiteral("P")));
    CHECK(score.hasSelection());
    song.editor.deleteAtCaret();
    CHECK(score.hasSelection());
}

TEST_CASE("Score gestures: a barline is taken where it is drawn, a repeat's too") {
    Quarters song;
    auto& gestures = song.gestures;
    song.score.setRepeats(1, {{QStringLiteral("times"), 2}});
    REQUIRE(song.laidOut());
    constexpr double kReach = 0.5;
    for (const int measure : {0, 1, 2}) {
        const QRectF box = song.score.measureBox(0, measure);
        const double x = gestures.barlineAt(0, measure).value(QStringLiteral("x")).toDouble();
        const double y = box.center().y();
        CHECK(gestures.barlineUnder(0, x, y, kReach) == measure);
        CHECK(gestures.barlineUnder(0, x - 0.4, y, kReach) == measure);
        CHECK(gestures.barlineUnder(0, x + 0.4, y, kReach) == measure);
        CHECK(gestures.barlineUnder(0, x - 0.6, y, kReach) == -1);
        CHECK(gestures.barlineUnder(0, x + 0.6, y, kReach) == -1);
        CHECK(gestures.barlineUnder(0, x, box.top() - 1.0, kReach) == -1);
    }
    const double end = song.score.measureBox(0, 1).right();
    CHECK(gestures.barlineAt(0, 1).value(QStringLiteral("x")).toDouble() > end + 0.3);
    CHECK(gestures.barlineUnder(9, end, 0.0, kReach) == -1);
}

TEST_CASE("Score gestures: a caret that dims the rest leaves its measure clear") {
    Quarters song;
    const auto& gestures = song.gestures;
    const QRectF second = song.score.measureBox(0, 1);
    const auto over = [&](const QPointF& at) {
        int count = 0;
        for (const QVariant& veil : gestures.veils(0, 1)) {
            count += veil.toRectF().contains(at) ? 1 : 0;
        }
        return count;
    };
    CHECK(over(second.center()) == 0);
    CHECK(over(song.score.measureBox(0, 0).center()) == 1);
    CHECK(over(song.score.measureBox(0, 2).center()) == 1);
}

TEST_CASE("Score gestures: a barline is a line on each staff with a grip between them") {
    Quarters song;
    const QRectF box = song.score.measureBox(0, 0);
    const QVariantMap bar = song.gestures.barlineAt(0, 0);
    CHECK(std::abs(bar.value(QStringLiteral("x")).toDouble() - box.right()) < 0.6);
    const QVariantList pieces = bar.value(QStringLiteral("pieces")).toList();
    REQUIRE(pieces.size() == 2);
    const double grip = bar.value(QStringLiteral("grip")).toDouble();
    CHECK(grip > pieces.front().toPointF().y());
    CHECK(grip < pieces.back().toPointF().x());
    CHECK(song.gestures.barlineAt(0, 999).isEmpty());

    song.score.setView(ScoreDocument::View::Tablature);
    REQUIRE(song.laidOut());
    const QVariantMap alone = song.gestures.barlineAt(0, 0);
    REQUIRE(alone.value(QStringLiteral("pieces")).toList().size() == 1);
    CHECK(alone.value(QStringLiteral("grip")).toDouble() >
          alone.value(QStringLiteral("pieces")).toList().front().toPointF().y());
}

TEST_CASE("Score gestures: the loop's row keeps off the notes above its staff") {
    SongToEdit song("new");
    auto& score = song.score;
    ghostnote::app::ScoreGestures gestures;
    gestures.setDocument(&score);
    const double empty = gestures.systemInk(0, 0).top();
    // Fret 22 of the first string, far over the staff.
    score.typeDigit(2);
    score.typeDigit(2);
    score.endTyping();
    REQUIRE(song.laidOut());
    const QRectF ink = gestures.systemInk(0, 0);
    CHECK(ink.top() <= empty);
    CHECK(gestures.loopSpans(0, 0, 0).value(0).toRectF().bottom() < ink.top());
}

TEST_CASE("Barline previews can be cancelled or committed in one step") {
    SongToEdit song("new");
    auto& score = song.score;
    ghostnote::app::ScoreGestures gestures;
    gestures.setDocument(&score);
    REQUIRE(song.laidOut());
    score.previewSpacing(125);
    CHECK(score.previewing());
    CHECK_FALSE(score.modified());
    score.cancelPreview();
    CHECK_FALSE(score.previewing());
    gestures.changeBreak(1, static_cast<int>(ScoreDocument::Break::Keep));
    REQUIRE(song.laidOut());
    score.caretToMeasure(1);
    CHECK(score.caretBreak() == static_cast<int>(ScoreDocument::Break::Keep));
    score.undo();
    REQUIRE(song.laidOut());
    CHECK_FALSE(score.modified());
    gestures.groupMeasures(2);
    REQUIRE(song.laidOut());
    score.caretToMeasure(2);
    CHECK(score.caretBreak() == static_cast<int>(ScoreDocument::Break::System));
    score.undo();
    REQUIRE(song.laidOut());
    CHECK_FALSE(score.modified());
}

TEST_CASE("app.score barline previews preserve the selection and affect one measure") {
    SongToEdit song("new");
    auto& score = song.score;
    score.caretToMeasure(1);
    score.extendSelection(2);
    score.previewSpacingAt(2, 135);
    REQUIRE(score.previewing());
    score.commitPreview();
    REQUIRE(song.laidOut());
    CHECK(score.spacingAt(2) == 135);
    CHECK(score.spacingAt(3) == 100);
    CHECK(score.selectionFirst() == 1);
    CHECK(score.selectionLast() == 3);
    score.setSpacingAt(2, 100);
    CHECK(score.spacingAt(2) == 100);
    score.undo();
    CHECK(score.spacingAt(2) == 135);
}

TEST_CASE("app.score second heading line edits the original field") {
    SongToEdit song("new");
    auto& score = song.score;
    score.setCredit(0, QStringLiteral("First\nSecond"));
    score.setCredit(2, QStringLiteral("Artist"));
    REQUIRE(song.laidOut());
    ghostnote::app::ScoreGestures gestures;
    gestures.setDocument(&score);
    int matched = 0;
    for (const auto& item : score.page(0)->texts) {
        if (item.text == "Second" || item.text == "Artist") {
            CHECK(gestures.creditUnder(0, item.origin.x, item.origin.y) ==
                  (item.text == "Second" ? 0 : 2));
            ++matched;
        }
    }
    CHECK(matched == 2);
}

TEST_CASE("app.score every line of a heading broken for the page edits its field") {
    SongToEdit song("new");
    auto& score = song.score;
    std::string title;
    for (int i = 0; i < 40; ++i) {
        title += (i > 0 ? " " : "") + std::string("longword");
    }
    score.setCredit(0, QString::fromStdString(title));
    score.setCredit(2, QStringLiteral("Artist"));
    REQUIRE(song.laidOut());
    ghostnote::app::ScoreGestures gestures;
    gestures.setDocument(&score);
    int lines = 0;
    for (const auto& item : score.page(0)->texts) {
        if (item.text.starts_with("longword")) {
            ++lines;
            CHECK(gestures.creditUnder(0, item.origin.x, item.origin.y) == 0);
        } else if (item.text == "Artist") {
            CHECK(gestures.creditUnder(0, item.origin.x, item.origin.y) == 2);
        }
    }
    CHECK(lines > 1);
}
